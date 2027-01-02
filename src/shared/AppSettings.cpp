/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

#include "base/Base.h"
#include "base/File.h"
#include "base/Pixmap.h"
#include "base/SettingsUtil.h"
#include "base/Crypto.h"
#include "base/FileWatcher.h"
#include "base/SquareTreeParser.h"
#include "base/UITask.h"
#if OS_WIN
#include "base/Win.h"
#elif !OS_WASM
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "gui/Dpi.h"
#if !defined(SUMATRA_NG)
#include "base/ScopedWin.h"
#include "gui/PlatformFont.h"
#endif
#include "base/Timer.h"

#include "gui/UIModels.h"

#include "Settings.h"
#include "Version.h"
#include "Commands.h"
#include "DisplayMode.h"
#include "DocController.h"
#include "EngineBase.h"
#include "base/GuessFileType.h"
#include "EngineAll.h"
#include "PdfCad.h"
#include "SumatraConfig.h"
#include "FileHistory.h"
#include "SumatraPDF.h"
#if !defined(SUMATRA_NG)
#include "AIChatTypes.h"
#include "AIChatPanel.h"
#include "WindowTab.h"
#include "MainWindow.h"
#include "DisplayModel.h"
#endif
#include "AppTools.h"
#if !defined(SUMATRA_NG)
#include "Favorites.h"
#include "Menu.h"
#include "HomePage.h"
#include "Toolbar.h"
#endif
#include "FileThumbnails.h"
#include "Translations.h"
#include "PdfDate.h"
#if defined(SUMATRA_NG)
#include "ShortcutParse.h"
#endif
#include "Accelerators.h"
#include "Theme.h"
#include "PdfDarkMode.h"
#if defined(SUMATRA_NG)
#include "CachedObjects.h"
#include "PagePosition.h"
#include "GlobalHotkeys.h"
#include "ExplorerQuickLook.h"
#endif
#include "ReadAloud.h"
#include "Notifications.h"
#if defined(SUMATRA_NG)
#include "gui/WasmBridge.h"
#else
#include "ExplorerQuickLook.h"
#include "Tabs.h"
#include "GlobalHotkeys.h"
#include "PagePosition.h"
#include "CachedObjects.h"
#include "SessionStateCommon.h"
#endif
#include "AppSettings.h"
#include "ToolbarCommon.h"
#include "MouseMode.h"
void ReloadSettingsUpdateWindows();
#if defined(SUMATRA_NG)
void HomePageInvalidateLayoutCache();
int CmdIdFromVirtualZoom(float virtualZoom); // Menu.h
void ApplySettingsToWindowsUi(bool optionalFeaturesChanged);
#endif

// workaround for OnMenuExit
// if this flag is set, CloseWindow will not save prefs before closing the window.
bool gDontSaveSettings = false;
// set once the app has started to exit: its windows are closing for good
bool gAppQuitting = false;

// coalesces ScheduleSaveSettings() onto one uitask; a sync SaveSettings()
// clears it so a pending post becomes a no-op
static bool gSaveSettingsPending = false;

#if !defined(SUMATRA_NG) && OS_WIN
constexpr int kSaveSessionIntervalMax = 24 * 60;
constexpr int kMinuteInMs = 60 * 1000;

static UINT_PTR gSaveSessionTimerId = 0;
static int gSaveSessionInterval = 0;

extern bool gIsStartup; // SearchAndDDE.h

static void CALLBACK SaveSessionTimerProc(HWND, UINT, UINT_PTR, DWORD) {
    if (gIsStartup || len(gWindows) == 0) {
        return;
    }
    SaveSettingsNow();
    SaveAnnotationCheckpoints();
}

static void ConfigureSaveSessionTimer() {
    int interval = gSettings ? gSettings->saveSessionInterval : 0;
    setMinMax(interval, 0, kSaveSessionIntervalMax);
    if (interval == gSaveSessionInterval && (interval == 0 || gSaveSessionTimerId != 0)) {
        return;
    }

    if (gSaveSessionTimerId) {
        KillTimer(nullptr, gSaveSessionTimerId);
        gSaveSessionTimerId = 0;
    }
    gSaveSessionInterval = interval;
    if (interval > 0) {
        gSaveSessionTimerId = SetTimer(nullptr, 0, interval * kMinuteInMs, SaveSessionTimerProc);
        ReportIf(!gSaveSessionTimerId);
    }
}
#endif

// last bytes we wrote (or loaded). Watcher reloads and SaveSettings() writes
// are skipped when the file / serialized prefs still match this.
static Str gLastSavedPrefs;

// Settings that couldn't be written, for the next LoadSettings() to parse
// instead of the file (see ForceReloadSettings).
static Str gInMemoryPrefs;

static bool IsLastSavedPrefs(Str s) {
    return len(gLastSavedPrefs) == len(s) && str::Eq(gLastSavedPrefs, s);
}

static void RememberLastSavedPrefs(Str s) {
    Str copy = str::Dup(s);
    FreeSecret(&gLastSavedPrefs);
    gLastSavedPrefs = copy;
}

#if !defined(SUMATRA_NG)
// SumatraPDF.cpp
extern void RememberDefaultWindowPosition(MainWindow* win);
#endif

static WatchedFile* gWatchedSettingsFile = nullptr;
static bool gSettingsWatchRequested = false;

static DocumentColorsFollowTheme MapLegacyDocumentColorMode(Str v) {
    if (str::EqI(v, StrL("auto"))) {
        return DocumentColorsFollowTheme::Smart;
    }
    if (str::EqI(v, StrL("black"))) {
        return DocumentColorsFollowTheme::Legacy;
    }
    return DocumentColorsFollowTheme::Off;
}

// the black-on-white a document renders as when FixedPageUI says nothing
constexpr Color kColBlackDefault = 0x000000;
constexpr Color kColWhiteDefault = 0xFFFFFF;

// Migrate FixedPageUI.InvertColors and DocumentColorMode to DocumentColorsFollowTheme
static bool MigrateDocumentColorsFollowThemeSetting(Str prefsData) {
    if (len(prefsData) == 0) {
        return false;
    }
    SquareTreeNode* root = ParseSquareTree(prefsData);
    if (!root) {
        return false;
    }

    Str newSetting = root->GetValue(StrL("DocumentColorsFollowTheme"));
    if (!str::IsNull(newSetting)) {
        delete root;
        DocumentColorsFollowTheme mode = GetDocumentColorsFollowTheme();
        SetDocumentColorsFollowTheme(mode);
        return false;
    }

    Str oldSetting = root->GetValue(StrL("DocumentColorMode"));
    bool hadOldSetting = !str::IsNull(oldSetting);

    bool hadInvertColors = false;
    SquareTreeNode* fixedPageUI = root->GetChild(StrL("FixedPageUI"));
    if (fixedPageUI) {
        Str invertColors = fixedPageUI->GetValue(StrL("InvertColors"));
        hadInvertColors = str::EqI(invertColors, StrL("true"));
    }

    delete root;

    if (hadOldSetting) {
        SetDocumentColorsFollowTheme(MapLegacyDocumentColorMode(oldSetting));
        return true;
    }
    if (hadInvertColors) {
        // InvertColors meant "swap FixedPageUI TextColor and BackgroundColor",
        // so swap them: that's still what those two settings do, it doesn't
        // depend on the theme, and it's what the user was looking at in 3.6.
        //
        // This used to map to DocumentColorsFollowTheme::Smart, which inverted
        // back when the mapping was written. 37f920ff0 then redefined smart as
        // "match the UI theme, don't swap black/white", which quietly turned
        // this migration into "light pages" for anyone on a light theme.
        Color text = ParseColor(gSettings->fixedPageUI.textColor.s, kColBlackDefault);
        Color bg = ParseColor(gSettings->fixedPageUI.backgroundColor.s, kColWhiteDefault);
        SetColorText(gSettings->fixedPageUI.textColor, SerializeColorTemp(bg));
        SetColorText(gSettings->fixedPageUI.backgroundColor, SerializeColorTemp(text));
        SetDocumentColorsFollowTheme(DocumentColorsFollowTheme::Off);
        return true;
    }
    return false;
}

// 3.6 had only the ShowToolbar bools. Toolbar and Fullscreen.Toolbar have
// defaults, so whether the file sets them has to be checked in the file (#6714).
static bool MigrateToolbarSettings(Str prefsData) {
    SquareTreeNode* root = len(prefsData) > 0 ? ParseSquareTree(prefsData) : nullptr;
    if (!root) {
        return false;
    }
    bool migrated = false;
    Str toolbar = root->GetValue(StrL("Toolbar"));
    if (SeqStrIndexIS(gToolbarModeNames, toolbar) < 0) {
        SetToolbarMode(gSettings->showToolbar ? kToolbarShow : kToolbarHide);
        migrated = !str::IsNull(toolbar) || !gSettings->showToolbar;
    }
    SquareTreeNode* fullscreen = root->GetChild(StrL("Fullscreen"));
    if (fullscreen) {
        Str toolbarFull = fullscreen->GetValue(StrL("Toolbar"));
        if (SeqStrIndexIS(gToolbarModeNames, toolbarFull) < 0) {
            SetFullscreenToolbarMode(gSettings->fullscreen.showToolbar ? kToolbarShow : kToolbarHide);
            migrated |= !str::IsNull(toolbarFull) || gSettings->fullscreen.showToolbar;
        }
    }
    delete root;
    return migrated;
}

// Older ng builds stored Unix nanoseconds here. Convert realistic post-2001
// values once so Windows can read them too.
static bool MigrateLegacyFileTime(FILETIME* ft) {
    constexpr u64 kLegacyMin = 1000000000000000000ULL;
    u64 value = FileTimeToU64(*ft);
    if (value < kLegacyMin) {
        return false;
    }
    *ft = FileTimeFromU64(kFileTimeUnixEpoch + value / 100);
    return true;
}

#if !defined(SUMATRA_NG)
// UI fonts are cached per DPI so windows on monitors with different scale
// factors get correctly sized fonts. User-set sizes (UIFontSize, TreeFontSize)
// are pixel sizes and used as-is at every DPI.
struct UiFontsAtDpi {
    int dpi = 0;
    PlatformFont* appFont = nullptr;
    PlatformFont* biggerAppFont = nullptr;
    PlatformFont* appMenuFont = nullptr;
    PlatformFont* sidebarLabelFont = nullptr;
    PlatformFont* treeFontEx[4] = {nullptr, nullptr, nullptr, nullptr};
};

static Vec<UiFontsAtDpi> gUiFontsAtDpi;

// the returned pointer is only valid until the next call (Vec can reallocate)
static UiFontsAtDpi* GetUiFontsAtDpi(int dpi) {
    int n = len(gUiFontsAtDpi);
    for (int i = 0; i < n; i++) {
        if (gUiFontsAtDpi[i].dpi == dpi) {
            return &gUiFontsAtDpi[i];
        }
    }
    UiFontsAtDpi e;
    e.dpi = dpi;
    VecAppend(gUiFontsAtDpi, e);
    return &gUiFontsAtDpi[n];
}

static void ResetCachedFonts() {
    // Fonts are interned PlatformFonts, so just drop these per-DPI references;
    // old fonts stay valid for windows that still hold them.
    VecReset(gUiFontsAtDpi);
}
#endif

// number of weeks past since 2011-01-01
static int GetWeekCount() {
#if OS_WIN
    SYSTEMTIME date20110101{};
    date20110101.wYear = 2011;
    date20110101.wMonth = 1;
    date20110101.wDay = 1;
    FILETIME origTime, currTime;
    BOOL ok = SystemTimeToFileTime(&date20110101, &origTime);
    ReportIf(!ok);
    GetSystemTimeAsFileTime(&currTime);
    return (int)(currTime.dwHighDateTime - origTime.dwHighDateTime) / 1408;
    // 1408 == (10 * 1000 * 1000 * 60 * 60 * 24 * 7) / (1 << 32)
#else
    constexpr i64 kSecs20110101 = 1293840000;
    constexpr i64 kSecsPerWeek = 60 * 60 * 24 * 7;
    i64 now = (i64)time(nullptr);
    return (int)((now - kSecs20110101) / kSecsPerWeek);
#endif
}

static int cmpFloat(const float* a, const float* b) {
    if (*a < *b) {
        return -1;
    }
    if (*a > *b) {
        return 1;
    }
    return 0;
}

TempStr GetSettingsFileNameTemp() {
    return str::DupTemp(StrL("SumatraPDF-settings.txt"));
}

// this could be virtual path when running in app store
TempStr GetSettingsPathTemp() {
    return GetPathInAppDataDirTemp(GetSettingsFileNameTemp());
}

static void setMin(int& i, int minVal) {
    i = std::max(i, minVal);
}

static void ClampNonNegative(WindowMargin& m) {
    setMin(m.bottom, 0);
    setMin(m.top, 0);
    setMin(m.left, 0);
    setMin(m.right, 0);
}

static void ClampNonNegative(Size& size) {
    setMin(size.dx, 0);
    setMin(size.dy, 0);
}

static void AddStringArgIfSet(CommandArg** args, Str name, Str value) {
    if (str::IsEmptyOrWhiteSpace(value)) {
        return;
    }
    InsertArg(args, NewStringArg(name, value));
}

/* for every selection handler defined by user in advanced settings, create
    a command that will be inserted into a menu item */
static void CreateSelectionHandlerCommands() {
    // every handler reads the selection; only the ones that talk to a web
    // service need network access, so an Exe handler still works without it
    if (!HasPermission(Perm::CopySelection)) {
        return;
    }
    bool canUseInternet = HasPermission(Perm::InternetAccess);

    for (auto& sh : *gSettings->selectionHandlers) {
        if (!sh || str::IsEmptyOrWhiteSpace(sh->name)) {
            // can happen for bad selection handler definition
            continue;
        }
        bool hasExe = !str::IsEmptyOrWhiteSpace(sh->exe);
        bool hasUrl = !str::IsEmptyOrWhiteSpace(sh->url);
        if (!hasExe && !hasUrl) {
            continue;
        }
        if (!hasExe && !canUseInternet) {
            continue;
        }

        // args are a linked list; only attach the optional ones that are set so
        // a handler with just URL/Name/Key behaves exactly as it did before
        Str definition = hasExe ? sh->exe : sh->url;
        CommandArg* args = hasExe ? NewStringArg(kCmdArgExe, sh->exe) : NewStringArg(kCmdArgURL, sh->url);
        if (!hasExe) {
            AddStringArgIfSet(&args, kCmdArgMethod, sh->method);
            AddStringArgIfSet(&args, kCmdArgBody, sh->body);
            AddStringArgIfSet(&args, kCmdArgContentType, sh->contentType);
            AddStringArgIfSet(&args, kCmdArgHeaders, sh->headers);
        }
        AddStringArgIfSet(&args, kCmdArgSelectToolbar, sh->selectToolbarNameOrSvg);
        AddStringArgIfSet(&args, kCmdArgToolbarText, sh->toolbarText);
        AddStringArgIfSet(&args, kCmdArgToolbarSvgIcon, sh->toolbarSvgIcon);
        CreateCustomCommand(definition, CmdSelectionHandler, args, sh->name, sh->key);
    }
}

// Create one command per configured text snippet.
static void CreateTextSnippetCommands() {
    for (TextSnippet* ts : *gSettings->textSnippets) {
        if (!ts || str::IsEmptyOrWhiteSpace(ts->name) || str::IsEmptyOrWhiteSpace(ts->text)) {
            continue;
        }
        // Settings values are single-line: \n in Text is a line break.
        TempStr text = str::ReplaceTemp(ts->text, StrL("\\n"), StrL("\n"));
        CommandArg* args = NewStringArg(kCmdArgText, text);
        CreateCustomCommand(StrL(""), CmdInsertTextSnippet, args, ts->name, ts->key);
    }
}

// Create one command per custom text stamp.
static void CreateStampCommands() {
    for (Stamp* st : *gSettings->stamps) {
        if (!st || str::IsEmptyOrWhiteSpace(st->text)) {
            continue;
        }
        // Settings values are single-line: \n in Text is a line break.
        TempStr text = str::ReplaceTemp(st->text, StrL("\\n"), StrL("\n"));
        CommandArg* args = NewStringArg(kCmdArgText, text);
        AddStringArgIfSet(&args, kCmdArgColor, st->color.s);
        // the name is what menus and the palette show: one line
        TempStr name = str::ReplaceTemp(st->text, StrL("\\n"), StrL(" "));
        CreateCustomCommand(StrL(""), CmdInsertTextStamp, args, name, st->key);
    }
}

static void CreateExternalViewersCommands() {
    for (ExternalViewer* ev : *gSettings->externalViewers) {
        if (!ev || str::IsEmptyOrWhiteSpace(ev->commandLine)) {
            continue;
        }
        CommandArg* args = NewStringArg(kCmdArgCommandLine, ev->commandLine);
        AddStringArgIfSet(&args, kCmdArgFilter, ev->filter);
        AddStringArgIfSet(&args, kCmdArgToolbarText, ev->toolbarText);
        AddStringArgIfSet(&args, kCmdArgToolbarSvgIcon, ev->toolbarSvgIcon);
        CreateCustomCommand(StrL(""), CmdViewWithExternalViewer, args, ev->name, ev->key);
    }
}

// A command per zoom level the zoom buttons step through, in the same order, so
// the toolbar's zoom drop-down can offer every step. Most of the built-in levels
// have no command of their own; those get a CmdZoomCustom with the level as its
// argument, the same as the ZoomLevels ones.
static Vec<int> gZoomStepCmdIds;

Vec<int>* GetZoomStepCmdIds() {
    return &gZoomStepCmdIds;
}

static void CreateZoomCommands() {
    auto* prefs = gSettings;
    delete prefs->zoomLevelsCmdIds;
    prefs->zoomLevelsCmdIds = nullptr;
    VecReset(gZoomStepCmdIds);

    int n = len(*prefs->zoomLevels);
    if (n > 0) {
        // ZoomLevels replaces the built-in levels, for the buttons too
        Vec<int>* cmdIds = new Vec<int>();
        VecReserve(*cmdIds, n);
        prefs->zoomLevelsCmdIds = cmdIds;
        for (int i = 0; i < n; i++) {
            float zoomLevel = (*prefs->zoomLevels)[i];
            CommandArg* arg = NewFloatArg(kCmdArgLevel, zoomLevel);
            auto* cmd = CreateCustomCommand(StrL("CmdZoomCustom"), CmdZoomCustom, arg);
            VecInsertAt(*cmdIds, i, cmd->id);
            VecAppend(gZoomStepCmdIds, cmd->id);
        }
        return;
    }
    float* levels = GetDefaultZoomLevels(&n);
    for (int i = 0; i < n; i++) {
        // the ones the Zoom menu already has a command for keep it, so they
        // keep their shortcut and don't turn into a second, identical command
        int cmdId = CmdIdFromVirtualZoom(levels[i]);
        if (cmdId == CmdZoomCustom) {
            CommandArg* arg = NewFloatArg(kCmdArgLevel, levels[i]);
            cmdId = CreateCustomCommand(StrL("CmdZoomCustom"), CmdZoomCustom, arg)->id;
        }
        VecAppend(gZoomStepCmdIds, cmdId);
    }
}

// Every entry in the Shortcuts section is its own thing: it has its own Name,
// its own Key and possibly its own toolbar button. Two entries must therefore
// never share a CustomCommand or command id: the toolbar identifies a button
// (and its tooltip) by command id, so with duplicate ids all but one of the
// buttons ends up without a working tooltip (#5869).
//
// CreateCommandFromDefinition caches by definition string and may return a
// command that keeps its original id (no args). Always CloneCustomCommand so
// each shortcut gets a unique id with its name/key packed into the allocation.
static void CreateCustomShortcuts() {
    for (Shortcut* shortcut : *gSettings->shortcuts) {
        auto* base = CreateCommandFromDefinition(shortcut->cmd);
        if (!base) {
            continue;
        }
        auto* cmd = CloneCustomCommand(base, shortcut->name, shortcut->key);
        shortcut->cmdId = cmd->id;
    }
}

static AtomicBool gAIEnabled = {};
static AtomicInt gAIPolicyGeneration = {};
static AtomicBool gOnlineTranslationEnabled = {};

bool SettingsAIEnabled() {
    return AtomicBoolGet(&gAIEnabled);
}
int SettingsAIPolicyGeneration() {
    return AtomicIntGet(&gAIPolicyGeneration);
}
bool SettingsOnlineTranslationEnabled() {
    return AtomicBoolGet(&gOnlineTranslationEnabled);
}

bool OptionalFeatureCommandAllowed(int cmdId) {
    if (CustomCommand* custom = FindCustomCommand(cmdId)) cmdId = custom->origId;
    switch (cmdId) {
        case CmdToggleAIChat:
        case CmdAIChatWithClaudeCode:
        case CmdAIChatWithGrokBuild:
        case CmdAIChatWithOpenAICodex:
        case CmdAIChatWithAntiGravity:
        case CmdAIChatWithCustomAPI:
        case CmdTranslateSelectionWithGrokBuild:
        case CmdTranslateSelectionWithClaudeCode:
        case CmdTranslateSelectionWithOpenAICodex:
        case CmdTranslateSelectionWithAntiGravity:
            return SettingsAIEnabled() && HasPermission(Perm::AIChat | Perm::InternetAccess | Perm::DiskAccess);
        case CmdTranslateSelectionWithGoogle:
        case CmdTranslateSelectionWithDeepL:
            return SettingsOnlineTranslationEnabled() && HasPermission(Perm::InternetAccess);
        case CmdTranslateSelection:
        case CmdTranslateSelectionTooltip:
            return OptionalFeatureCommandAllowed(CmdAIChatWithClaudeCode) ||
                   OptionalFeatureCommandAllowed(CmdTranslateSelectionWithGoogle);
        default:
            return true;
    }
}

/* Caller needs to CleanUpSettings() */
void ApplySettingsToOpenWindows() {
    bool ai = gSettings && gSettings->enableAI && HasPermission(Perm::InternetAccess);
    bool onlineTranslation = gSettings && gSettings->enableOnlineTranslation && HasPermission(Perm::InternetAccess);
    bool aiChanged = ai != SettingsAIEnabled();
    bool optionalFeaturesChanged = aiChanged || onlineTranslation != SettingsOnlineTranslationEnabled();
    if (aiChanged) AtomicIntInc(&gAIPolicyGeneration);
    AtomicBoolSet(&gAIEnabled, ai);
    AtomicBoolSet(&gOnlineTranslationEnabled, onlineTranslation);
    if (optionalFeaturesChanged) {
        FreeAcceleratorTables();
        CreateSumatraAcceleratorTable();
    }
    if (gSettings) {
        setMinMax(gSettings->saveMemory, 0, 100);
        AtomicIntSet(&gSaveMemory, gSettings->saveMemory);
    }
#if !defined(SUMATRA_NG) && OS_WIN
    ConfigureSaveSessionTimer();
#endif
#if !defined(SUMATRA_NG)
    if (optionalFeaturesChanged) {
        HomePageInvalidateLayoutCache();
        ApplyOptionalFeaturePrivacyToWindows();
    }
    for (MainWindow* win : gWindows) {
        // WindowMargin / PageSpacing are copied into DisplayModel at SetUiDpi;
        // pick up the reloaded prefs before the relayout below (issue #6018)
        if (DisplayModel* dm = win->AsFixed()) {
            int dpi = win->frameDpi > 0 ? win->frameDpi : DpiGetForHwnd(win->hwndFrame);
            dm->SetUiDpi(dpi);
        }
        ApplyMenuBarVisibility(win);
        // LoadSettings re-creates custom commands (themes, external viewers,
        // selection handlers, shortcuts) with fresh command ids. Menus still
        // hold the old ids unless rebuilt - without this, e.g. "Set theme ..."
        // does nothing until restart (issue #5822).
        RebuildMenuBarForWindow(win);
        ReCreateToolbar(win);
        ToolbarUpdateStateForWindow(win, true);
        UpdateFindbox(win);
        // force the relayout: toolbar size/font are not part of the layout
        // state snapshot (see issue #5136), and repaint the toolbar after it
        ScheduleUiUpdate(win, kUiForceRelayout | kUiToolbarDirty | kUiTabsDirty);
        for (WindowTab* tab : win->Tabs()) {
            UpdateTabPageText(tab);
        }
        win->RedrawAll(true);
    }
#else
    ApplySettingsToWindowsUi(optionalFeaturesChanged);
#endif
    ReRegisterGlobalHotkeys();
}

TabState* CloneTabState(const TabState* src) {
    TabState* dst = (TabState*)AllocStruct<TabState>();
    str::ReplaceWithCopy(&dst->filePath, src->filePath);
    str::ReplaceWithCopy(&dst->tabName, src->tabName);
    str::ReplaceWithCopy(&dst->displayMode, src->displayMode);
    str::ReplaceWithCopy(&dst->pageNo, src->pageNo);
    str::ReplaceWithCopy(&dst->zoom, src->zoom);
    dst->rotation = src->rotation;
    dst->scrollPos = src->scrollPos;
    dst->showToc = src->showToc;
    str::ReplaceWithCopy(&dst->sidebarView, src->sidebarView);
    dst->tocState = new Vec<int>(*src->tocState);
    dst->group = src->group;
    str::ReplaceWithCopy(&dst->groupName, src->groupName);
    str::ReplaceWithCopy(&dst->groupColor.s, src->groupColor.s);
    dst->groupCollapsed = src->groupCollapsed;
    return dst;
}

// session snapshot loaded at startup. Also the source of state for re-saving
// not-yet-loaded (lazy) tabs, kept mirroring the live session by
// SyncInitialSessionData() so it never carries closed-window entries.
Vec<SessionData*>* gInitialSessionData = nullptr;
// bumped when gInitialSessionData is rebuilt, freeing its SessionData
int gInitialSessionDataGen = 0;

#if defined(SUMATRA_NG)
// The ng shell installs the window session save hook. Console tools also link
// this settings module and have no windows.
void (*gRememberSessionStateFn)() = nullptr;
#endif

// Session state and string forms of parsed values, ready to serialize.
static void SyncSettingsForSerialize() {
    // Advanced Settings and the command palette change only the modes
    SyncLegacyToolbarSettings();
#if defined(SUMATRA_NG)
    // update display states for all tabs, then snapshot the session
    if (gRememberSessionStateFn) {
        gRememberSessionStateFn();
    }
#else
    SaveWindowSessionState();
#endif

    // remove entries which should (no longer) be remembered
    FileHistoryPurge(!gSettings->rememberStatePerDocument);
    // update display mode and zoom fields from internal values.
    // "page aspect" is not a DisplayMode enum value — keep the string.
    if (!IsPageAspectDisplayMode(gSettings->defaultDisplayMode)) {
        str::ReplaceWithCopy(&gSettings->defaultDisplayMode, DisplayModeToString(gSettings->defaultDisplayModeEnum));
    }
    ZoomToString(&gSettings->defaultZoom, gSettings->defaultZoomFloat, nullptr);
    if (gSettings->imageUI.defaultZoomFloat != 0) {
        ZoomToString(&gSettings->imageUI.defaultZoom, gSettings->imageUI.defaultZoomFloat, nullptr);
    }
    if (gSettings->comicBookUI.defaultZoomFloat != 0) {
        ZoomToString(&gSettings->comicBookUI.defaultZoom, gSettings->comicBookUI.defaultZoomFloat, nullptr);
    }
}

// called whenever global preferences change or a file is
// added or removed from the file history (in order to keep
// the list of recently opened documents in sync)
// force: Open Settings File. -for-testing and exit skip every other save.
// If saving a recovery copy fails, retry before rotating the ordinary
// backup. Never block saving current settings because a backup failed.
static bool gSettingsBackupNeedsProtection = false;

static bool gOfflinePolicyFirstLoad = false;
static bool gLegacyMigrationPending = false;
static bool gCredentialMigrationInFlight = false;
static u32 gCredentialProfileGeneration = 0;

static void ShowLegacyCredentialMigrationWarning() {
    if (!gLegacyMigrationPending || gAppQuitting) return;
    MaybeDelayedWarningNotification(fmt("%s [%s](CmdProtectSavedCredentials)",
        Tr("Saved credentials are not yet protected. The system credential store may ask to be unlocked."),
        Tr("Protect saved credentials...")));
}

static void WipeCredentialContextTree(SquareTreeNode* node) {
    if (!node) return;
    for (auto* item : node->data) {
        if (item->child) WipeCredentialContextTree(item->child);
        else WipeSecret(item->str);
    }
}

#if !OS_WASM
enum class OfflinePref : u8 {
    Missing,
    Disabled,
    Enabled,
    Damaged
};

static OfflinePref ReadOfflinePref(Str path) {
    if (!file::Exists(path)) return OfflinePref::Missing;
    Str data = file::ReadFile(path);
    defer { FreeSecret(&data); };
    // Portable installations may deliberately start with an empty settings
    // file. Treat this as an unset choice, still checking for an offline backup.
    if (len(data) == 0) return file::GetSize(path) == 0 ? OfflinePref::Missing : OfflinePref::Damaged;
    if (str::IsEmptyOrWhiteSpace(data)) return OfflinePref::Missing;
    bool unclosed = false;
    SquareTreeNode* root = ParseSquareTree(data, &unclosed);
    defer {
        WipeCredentialContextTree(root);
        delete root;
    };
    if (!root || unclosed) return OfflinePref::Damaged;
    if (len(root->data) == 0) return OfflinePref::Missing;
    Str val = root->GetValue(StrL("OfflineMode"));
    if (str::IsNull(val)) return OfflinePref::Missing;
    // Match the settings parser's supported boolean spellings.
    bool enabled = (str::StartsWithI(val, StrL("true")) && (len(val) <= 4 || str::IsWs(val.s[4]))) ||
                   (str::StartsWithI(val, StrL("yes")) && (len(val) <= 3 || str::IsWs(val.s[3]))) || ParseInt(val) != 0;
    if (enabled) return OfflinePref::Enabled;
    if (str::EqI(val, StrL("false")) || str::EqI(val, StrL("no")) || str::Eq(val, StrL("0")))
        return OfflinePref::Disabled;
    return OfflinePref::Damaged;
}
#endif

void InitializeOfflineModeFromPrefs() {
#if !OS_WASM
    TempStr path = GetSettingsPathTemp();
    OfflinePref primary = ReadOfflinePref(path);
    bool offline = primary == OfflinePref::Enabled || primary == OfflinePref::Damaged;
    // A valid explicit choice wins. If the setting is absent, a recovered or
    // older profile must not silently undo an offline choice from a backup.
    if (primary == OfflinePref::Missing) {
        OfflinePref backup = ReadOfflinePref(str::JoinTemp(path, StrL(".bak")));
        OfflinePref recovery = ReadOfflinePref(str::JoinTemp(path, StrL(".bak.recovery")));
        offline = backup == OfflinePref::Enabled || backup == OfflinePref::Damaged ||
                  recovery == OfflinePref::Enabled || recovery == OfflinePref::Damaged;
    }
    SetProcessOfflineMode(offline);
    gOfflinePolicyFirstLoad = true;
#endif
}

static bool SettingsBytesHaveClosedBlocks(Str data) {
    bool unclosed = false;
    SquareTreeNode* root = ParseSquareTree(data, &unclosed);
    bool ok = root && !unclosed && len(root->data) > 0;
    WipeCredentialContextTree(root);
    delete root;
    return ok;
}

// A profile is identified by its settings directory, not by the executable.
// Every native reader holds a shared lock while using its settings. Recovery
// can upgrade only when all other participating instances have left. The lock
// file is never removed: on POSIX unlinking it would split the lock by inode.
// No settings data is stored in the lock file.
#if !OS_WASM
struct SettingsProfileLock {
#if OS_WIN
    HANDLE handle = INVALID_HANDLE_VALUE;
#else
    int fd = -1;
#endif
    bool locked = false;

    bool Open(Str path) {
#if OS_WIN
        handle = CreateFileW(CWStrTemp(path), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        return handle != INVALID_HANDLE_VALUE;
#else
        fd = open(CStrTemp(path), O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_RDWR, 0600);
        if (fd < 0) {
            return false;
        }
        struct stat st {};
        if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
            close(fd);
            fd = -1;
            return false;
        }
        return true;
#endif
    }

    bool Lock(bool exclusive, bool wait) {
#if OS_WIN
        OVERLAPPED ov{};
        DWORD flags = (exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0) | (wait ? 0 : LOCKFILE_FAIL_IMMEDIATELY);
        locked = handle != INVALID_HANDLE_VALUE && LockFileEx(handle, flags, 0, 1, 0, &ov);
#else
        if (fd < 0) {
            return false;
        }
        int op = (exclusive ? LOCK_EX : LOCK_SH) | (wait ? 0 : LOCK_NB);
        int result;
        do {
            result = flock(fd, op);
        } while (result != 0 && errno == EINTR);
        locked = result == 0;
#endif
        return locked;
    }

    bool Unlock() {
        if (!locked) {
            return true;
        }
#if OS_WIN
        OVERLAPPED ov{};
        bool ok = UnlockFileEx(handle, 0, 1, 0, &ov);
#else
        bool ok = flock(fd, LOCK_UN) == 0;
#endif
        if (ok) {
            locked = false;
        }
        return ok;
    }

    // The upgrade need not be atomic. Any other instance that acquires a
    // shared lock before us simply makes the nonblocking exclusive request
    // fail. Never write recovery data without a successful exclusive lock.
    bool TryExclusive() {
        if (!locked || !Unlock()) {
            return false;
        }
        if (Lock(true, false)) {
            return true;
        }
        Lock(false, true);
        return false;
    }

    bool ReturnToShared() {
        return Unlock() && Lock(false, true);
    }

    ~SettingsProfileLock() {
        Unlock();
#if OS_WIN
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
#else
        if (fd >= 0) {
            close(fd);
        }
#endif
    }
};

// A separate lock serialises writers without excluding readers. Like the
// profile lock, this empty file must not be unlinked between acquisitions.
enum class SettingsSaveLockResult : u8 { Acquired, Busy, Unavailable };

static SettingsSaveLockResult AcquireSettingsSaveLock(SettingsProfileLock& lock, Str path, int waitMs) {
    if (!lock.Open(str::JoinTemp(path, StrL(".save.lock")))) return SettingsSaveLockResult::Unavailable;
    u64 start = GetTickCount64();
    for (;;) {
        if (lock.Lock(true, false)) return SettingsSaveLockResult::Acquired;
#if OS_WIN
        if (GetLastError() != ERROR_LOCK_VIOLATION) return SettingsSaveLockResult::Unavailable;
#else
        if (errno != EWOULDBLOCK && errno != EAGAIN) return SettingsSaveLockResult::Unavailable;
#endif
        u64 elapsed = GetTickCount64() - start;
        if (elapsed >= (u64)waitMs) return SettingsSaveLockResult::Busy;
        SleepInMs(std::min(10, waitMs - (int)elapsed));
    }
}

static SettingsProfileLock gSettingsProfileLock;
static bool gSettingsProfileLockTried = false;

static void RegisterSettingsProfileUse() {
    if (gSettingsProfileLockTried) {
        return;
    }
    gSettingsProfileLockTried = true;
    TempStr path = str::JoinTemp(GetSettingsPathTemp(), StrL(".lock"));
    if (!gSettingsProfileLock.Open(path) || !gSettingsProfileLock.Lock(false, true)) {
        logf("Settings profile coordination unavailable; direct recovery disabled\n");
    }
}
#else
static void RegisterSettingsProfileUse() {}
#endif

#if !OS_WASM
// The platform digest helper returns zeroes if the provider is unavailable.
static bool ValidRecoveryDigest(const u8* digest) {
    constexpr u8 empty[32]{};
    return memcmp(digest, empty, sizeof(empty)) != 0;
}

static TempStr RecoveryPath(Str source) {
    if (len(source) == 0 || !gSettings || !gSettings->annotationRecovery || gForTesting || gDontSaveSettings ||
        !HasPermission(Perm::DiskAccess | Perm::SavePreferences) || len(gInMemoryPrefs) != 0 ||
        !str::EndsWithI(source, StrL(".pdf"))) {
        return {};
    }
    TempStr root = GetPathInAppDataDirTemp(StrL("AnnotationRecovery"));
    if (len(root) == 0 || path::IsOnNetworkDrive(root) || path::IsOnNetworkDrive(source)) {
        return {};
    }
    u8 key[32]{};
    CalcSHA2Digest(source, key);
    if (!ValidRecoveryDigest(key)) {
        return {};
    }
    return path::JoinTemp(root, str::JoinTemp(str::MemToHexTemp(Str((char*)key, 32)), StrL(".delta")));
}

// A pending checkpoint is never claimed by a newly opened tab. Hold the
// kernel lock until save, discard or normal destruction. A crash releases
// the lock without removing the last atomically published checkpoint.
struct AnnotationLease : EngineBase::RecoveryLease {
    SettingsProfileLock lock;
    Str path;

    bool Acquire(Str filePath) { return lock.Open(str::JoinTemp(filePath, StrL(".lock"))) && lock.Lock(true, false); }

    ~AnnotationLease() override {
        if (len(path)) {
            file::Delete(path);
            str::Free(path);
        }
    }
};

static bool WriteCheckpoint(EngineBase* engine, Str path) {
    auto* owner = (AnnotationLease*)engine->recoveryLease;
    if (owner && !str::Eq(owner->path, path)) {
        return false;
    }
    Str delta = EngineAnnotationDelta(engine);
    defer {
        FreeSecret(&delta);
    };
    if (len(delta) <= 72 || !ValidRecoveryDigest((u8*)delta.s + 8) || !ValidRecoveryDigest((u8*)delta.s + 40)) {
        return false;
    }
    if (owner) {
        return file::WriteFileAtomic(path, delta);
    }
    auto* lease = new AnnotationLease();
    if (!dir::CreateForFile(path) || !lease->Acquire(path) || !file::WriteFileAtomic(path, delta, false)) {
        delete lease;
        return false;
    }
    lease->path = str::Dup(path);
    engine->recoveryLease = lease;
    return true;
}
#endif

// Only a requested write that failed should produce a warning.
bool SaveAnnotationCheckpoint(EngineBase* engine) {
#if !OS_WASM
    if (engine && EngineHasUnsavedAnnotations(engine)) {
        TempStr path = RecoveryPath(engine->FilePath());
        return len(path) == 0 || WriteCheckpoint(engine, path);
    }
#endif
    return true;
}

bool HasAnnotationCheckpoint(Str source) {
#if OS_WASM
    return false;
#else
    TempStr path = RecoveryPath(source);
    AnnotationLease lease;
    return path && file::Exists(path) && lease.Acquire(path) && file::Exists(path);
#endif
}

TempStr RecoverAnnotationCopy(EngineBase* engine) {
#if OS_WASM
    return {};
#else
    if (!engine || engine->recoveryLease) {
        return {};
    }
    TempStr path = RecoveryPath(engine->FilePath());
    AnnotationLease lease;
    if (len(path) == 0 || !file::Exists(path) || !lease.Acquire(path)) {
        return {};
    }
    i64 size = file::GetSize(path);
    Str source = engine->FilePath();
    i64 sourceSize = file::GetSize(source);
    if (size <= 72 || size > 72 + kMaxRecoveryDelta || sourceSize <= 0 || sourceSize > kMaxRecoverySource) {
        return {};
    }
    Str delta = file::ReadFile(path);
    defer {
        FreeSecret(&delta);
    };
    if (len(delta) != size || !str::StartsWith(delta, StrL("SPDFAR01"))) {
        return {};
    }
    u8 digest[32]{};
    CalcSHA2Digest(Str(delta.s + 40, len(delta) - 40), digest);
    if (!ValidRecoveryDigest(digest) || memcmp(digest, delta.s + 8, 32) != 0) {
        return {};
    }
    Str original = file::ReadFile(source);
    defer {
        FreeSecret(&original);
    };
    if (len(original) != sourceSize) {
        return {};
    }
    CalcSHA2Digest(original, digest);
    if (!ValidRecoveryDigest(digest) || memcmp(digest, delta.s + 40, 32) != 0) {
        return {};
    }
    Str copy = str::Join(original, Str(delta.s + 72, len(delta) - 72));
    defer {
        FreeSecret(&copy);
    };
    if (len(copy) != sourceSize + size - 72) {
        return {};
    }
    // Never derive an output path from the checkpoint. Create a fresh file
    // even if an earlier recovery was edited, renamed or left open.
    for (int i = 1; i <= 1000; i++) {
        TempStr dst = path::JoinTemp(path::GetDirTemp(path), fmt("Recovered-%d.pdf", i));
        if (FileSystemEntryExists(dst)) {
            continue;
        }
        if (!file::WriteFileAtomic(dst, copy, false)) {
            return {};
        }
        file::Delete(path);
        return dst;
    }
    return {};
#endif
}

struct CredentialSaveOutcome {
    bool legacyRetained = false;
    bool sessionOnly = false;
};
// Strict mode is used for backup/recovery copies. Primary saves can keep
// only an identical legacy credential already present on disk, while a new
// value whose store is unavailable stays in memory with a visible warning.
static bool PrepareCredentialSaveBytes(Str* bytes, Str previous, bool retainLegacy, bool mayUseVault,
                                       CredentialSaveOutcome& outcome);
static void CredentialSessionOnlyWarning();
static bool CredentialSaveBoundaryUnitTest();
static bool CredentialForgetPlanUnitTest(Str path);

static bool ProtectCredentialCopy(Str* bytes) {
#if OS_WASM
    return true; // host-managed storage is outside the desktop vault
#else
    CredentialSaveOutcome outcome;
    return PrepareCredentialSaveBytes(bytes, {}, false, OS_WIN, outcome);
#endif
}

// Separate from the normal backup rotation. The current settings must first
// be safely copied to .bak. A failed replacement leaves .bak.recovery intact.
// The caller owns an exclusive profile lock and must suppress further writes
// from this process on success, then close/restart before loading documents.
static SettingsRecoveryResult RestoreSettingsRecoveryFiles(Str path) {
    TempStr backupPath = str::JoinTemp(path, StrL(".bak"));
    TempStr recoveryPath = str::JoinTemp(backupPath, StrL(".recovery"));
    Str recovery = file::ReadFile(recoveryPath);
    defer { FreeSecret(&recovery); };
    if (!SettingsBytesHaveClosedBlocks(recovery) || !ProtectCredentialCopy(&recovery)) {
        return SettingsRecoveryResult::Failed;
    }
    if (file::Exists(path)) {
        Str current = file::ReadFile(path);
        defer { FreeSecret(&current); };
        if (!SettingsBytesHaveClosedBlocks(current) || !ProtectCredentialCopy(&current) ||
            !file::WriteFileAtomic(backupPath, current)) {
            return SettingsRecoveryResult::Failed;
        }
    }
    if (!file::WriteFileAtomic(path, recovery)) {
        return SettingsRecoveryResult::Failed;
    }
    Str written = file::ReadFile(path);
    defer { FreeSecret(&written); };
    if (!str::Eq(written, recovery)) {
        logf("Settings restoration written; readback not verified, recovery retained\n");
        return SettingsRecoveryResult::Unverified;
    }
    // A failure removing the recovery copy is harmless; it can be resolved
    // explicitly on a later start. The primary file is already restored.
    if (!file::Delete(recoveryPath)) {
        logf("Settings restored; could not remove resolved recovery copy\n");
    }
    return SettingsRecoveryResult::Ok;
}


#if !OS_WASM
// Prepare all three raw snapshots before touching the filesystem. The
// caller holds the exclusive profile lock during Commit(); preparation may
// run on a worker (native secret stores can block). A partial commit is safe
// to retry: each replacement is itself a complete, usable settings snapshot.
// Never reconstruct session data from the currently open windows here.
enum class CredentialMigrationResult { Unchanged, Rewritten, Failed, Conflict, Partial };

struct CredentialMigrationPlan {
    struct Snapshot {
        Str path;
        Str original;
        Str replacement;
        bool exists = false;
        ~Snapshot() {
            str::Free(path);
            FreeSecret(&original);
            FreeSecret(&replacement);
        }
        bool StillOriginal() const {
            if (file::Exists(path) != exists) return false;
            if (!exists) return true;
            Str current = file::ReadFile(path);
            defer { FreeSecret(&current); };
            if (len(current) == 0 && file::GetSize(path) != 0) return false;
            return str::Eq(current, original);
        }
    } snapshots[3];
    bool ready = false;
    bool changed = false;
    CredentialMigrationPlan() = default;
    CredentialMigrationPlan(const CredentialMigrationPlan&) = delete;
    CredentialMigrationPlan& operator=(const CredentialMigrationPlan&) = delete;

    template <typename Protector>
    bool Prepare(Str path, Protector protect) {
        return PrepareWithPaths(path, [protect](Str, Str data, Str* output) { return protect(data, output); });
    }

    template <typename Protector>
    bool PrepareWithPaths(Str path, Protector protect) {
        // Single-use: prepare the old data, then commit exactly those bytes.
        if (len(snapshots[0].path) != 0 || len(path) == 0) return false;
        snapshots[0].path = str::Dup(path);
        snapshots[1].path = str::Dup(str::JoinTemp(path, StrL(".bak")));
        snapshots[2].path = str::Dup(str::JoinTemp(path, StrL(".bak.recovery")));
        for (auto& s : snapshots) {
            if (len(s.path) == 0) return false;
            s.exists = file::Exists(s.path);
            if (!s.exists) continue;
            s.original = file::ReadFile(s.path);
            // A deliberate zero-byte settings file contains no credentials.
            // Do not create defaults or overwrite unreadable/damaged files.
            if (len(s.original) == 0) {
                if (file::GetSize(s.path) != 0) return false;
                continue;
            }
            if (!SettingsBytesHaveClosedBlocks(s.original)) return false;
            auto result = protect(s.path, s.original, &s.replacement);
            if (result == SecretRewriteResult::Failed) return false;
            if (result == SecretRewriteResult::Rewritten) {
                if (len(s.replacement) == 0 || !SettingsBytesHaveClosedBlocks(s.replacement)) return false;
                changed = true;
            } else if (len(s.replacement) != 0) {
                return false;
            }
        }
        return ready = true;
    }

    CredentialMigrationResult Commit(bool primaryLast = false) {
        if (!ready) return CredentialMigrationResult::Failed;
        ready = false;
        for (const auto& s : snapshots) {
            if (!s.StillOriginal()) return CredentialMigrationResult::Conflict;
        }
        if (!changed) return CredentialMigrationResult::Unchanged;
        bool written = false;
        for (int i = 0; i < dimofi(snapshots); ++i) {
            auto& s = snapshots[primaryLast ? (i + 1) % dimofi(snapshots) : i];
            if (len(s.replacement) == 0) continue;
            if (!s.StillOriginal()) {
                return written ? CredentialMigrationResult::Partial : CredentialMigrationResult::Conflict;
            }
            if (!file::WriteFileAtomic(s.path, s.replacement)) {
                return written ? CredentialMigrationResult::Partial : CredentialMigrationResult::Failed;
            }
            written = true;
            Str readback = file::ReadFile(s.path);
            defer { FreeSecret(&readback); };
            if (!str::Eq(readback, s.replacement)) return CredentialMigrationResult::Partial;
        }
        return CredentialMigrationResult::Rewritten;
    }
};

// A deterministic fixture codec only checks the migration transaction, not
// encryption. Native credential roundtrips are tested separately.
static SecretRewriteResult ProtectMigrationFixture(Str data, Str* replacement) {
    *replacement = {};
    if (str::Contains(data, StrL("synthetic-fail"))) return SecretRewriteResult::Failed;
    if (!str::Contains(data, StrL("synthetic-legacy-key"))) return SecretRewriteResult::Unchanged;
    *replacement = str::Dup(str::ReplaceTemp(data, StrL("synthetic-legacy-key"), StrL("synthetic-protected-key")));
    return SecretRewriteResult::Rewritten;
}

static bool CredentialMigrationPlanUnitTest(Str path) {
    TempStr backup = str::JoinTemp(path, StrL(".bak"));
    TempStr recovery = str::JoinTemp(path, StrL(".bak.recovery"));
    constexpr Str current = StrL("UiLanguage = en\nOnlineApiKey = synthetic-legacy-key\n");
    constexpr Str older = StrL("UiLanguage = de\nOnlineApiKey = synthetic-legacy-key\n");
    constexpr Str failed = StrL("UiLanguage = fr\nOnlineApiKey = synthetic-fail\n");
    constexpr Str protectedCurrent = StrL("UiLanguage = en\nOnlineApiKey = synthetic-protected-key\n");
    constexpr Str protectedOlder = StrL("UiLanguage = de\nOnlineApiKey = synthetic-protected-key\n");
    auto equals = [](Str p, Str expected) {
        Str data = file::ReadFile(p);
        defer { FreeSecret(&data); };
        return str::Eq(data, expected);
    };
    if (!file::WriteFileAtomic(path, current) || !file::WriteFileAtomic(backup, older) ||
        !file::WriteFileAtomic(recovery, failed)) return false;
    {
        CredentialMigrationPlan plan;
        if (plan.Prepare(path, ProtectMigrationFixture) || plan.Commit() != CredentialMigrationResult::Failed ||
            !equals(path, current) || !equals(backup, older) || !equals(recovery, failed)) return false;
    }
    if (!file::WriteFileAtomic(recovery, current)) return false;
    {
        CredentialMigrationPlan plan;
        if (!plan.Prepare(path, ProtectMigrationFixture) || !file::WriteFileAtomic(backup, current) ||
            plan.Commit() != CredentialMigrationResult::Conflict || !equals(path, current) ||
            !equals(backup, current) || !equals(recovery, current)) return false;
    }
    if (!file::WriteFileAtomic(backup, older)) return false;
    {
        CredentialMigrationPlan plan;
        if (!plan.Prepare(path, ProtectMigrationFixture) || plan.Commit() != CredentialMigrationResult::Rewritten ||
            !equals(path, protectedCurrent) || !equals(backup, protectedOlder) ||
            !equals(recovery, protectedCurrent)) return false;
    }
    {
        CredentialMigrationPlan plan;
        if (!plan.Prepare(path, ProtectMigrationFixture) || plan.Commit() != CredentialMigrationResult::Unchanged ||
            !equals(path, protectedCurrent) || !equals(backup, protectedOlder) ||
            !equals(recovery, protectedCurrent)) return false;
    }
    // A profile may legitimately have no recovery file. No new file is
    // created merely to migrate credentials.
    if (!file::Delete(recovery) || !file::WriteFileAtomic(path, current)) return false;
    {
        CredentialMigrationPlan plan;
        if (!plan.Prepare(path, ProtectMigrationFixture) || plan.Commit() != CredentialMigrationResult::Rewritten ||
            !equals(path, protectedCurrent) || !equals(backup, protectedOlder) || file::Exists(recovery)) return false;
    }
    return true;
}

static bool ProfileNeedsCredentialMigration(Str path) {
    TempStr paths[] = {path, str::JoinTemp(path, StrL(".bak")), str::JoinTemp(path, StrL(".bak.recovery"))};
    for (Str candidate : paths) {
        if (!file::Exists(candidate)) continue;
        Str data = file::ReadFile(candidate);
        defer { FreeSecret(&data); };
        bool damaged = false;
        if (HasUnprotectedSettingsSecrets(&gSettingsInfo, data, &damaged)) return true;
    }
    return false;
}

#if OS_WIN
// DPAPI is noninteractive. This migration operates on raw snapshots before
// settings are loaded, not on live window/session state. Other native stores
// need a separate background/user-approved migration path.
static CredentialMigrationResult MigrateWindowsCredentialFiles(Str path) {
    if (!gSettingsProfileLock.locked || !gSettingsProfileLock.TryExclusive()) {
        return CredentialMigrationResult::Conflict;
    }
    defer {
        if (!gSettingsProfileLock.ReturnToShared()) {
            logf("Settings profile coordination could not be restored after credential migration\n");
        }
    };
    CredentialMigrationPlan plan;
    if (!plan.Prepare(path, ProtectSettingsSnapshot)) return CredentialMigrationResult::Failed;
    return plan.Commit();
}

// Native integration test: the same profile transaction, but deliberately
// disposable settings files and a synthetic web key, with independent page
// positions in primary, normal backup and protected recovery snapshots.
static bool NativeWindowsCredentialMigrationTest(Str path) {
    TempStr backup = str::JoinTemp(path, StrL(".bak"));
    TempStr recovery = str::JoinTemp(path, StrL(".bak.recovery"));
    constexpr Str canary = StrL("synthetic-native-migration-key");
    Str paths[] = {path, backup, recovery};
    for (int i = 0; i < dimofi(paths); ++i) {
        TempStr snapshot = fmt("UiLanguage = en\nOnlineServer = http://127.0.0.1:9332\n"
                               "OnlineApiKey = %s\nFileStates [\n [\n FilePath = C:/test/synthetic.pdf\n"
                               " PageNo = %d\n ]\n]\n", canary, i + 17);
        if (!file::WriteFileAtomic(paths[i], snapshot)) return false;
    }
    if (!ProfileNeedsCredentialMigration(path)) return false;
    CredentialMigrationPlan plan;
    if (!plan.Prepare(path, ProtectSettingsSnapshot) || plan.Commit() != CredentialMigrationResult::Rewritten) {
        return false;
    }
    for (int i = 0; i < dimofi(paths); ++i) {
        Str snapshot = file::ReadFile(paths[i]);
        defer { FreeSecret(&snapshot); };
        if (len(snapshot) == 0 || str::Contains(snapshot, canary)) return false;
        Settings* settings = NewSettings(snapshot);
        if (!settings) return false;
        defer { DeleteSettings(settings); };
        if (len(*settings->fileStates) != 1 ||
            !str::Eq((*settings->fileStates)[0]->pageNo, fmt("%d", i + 17)) ||
            !IsSealedLocalSecret(settings->onlineApiKey)) return false;
        Str revealed = ReadSettingsCredential(StrL("OnlineApiKey"), settings->onlineApiKey, settings->onlineServer);
        defer { FreeSecret(&revealed); };
        if (!str::Eq(revealed, canary)) return false;
        Str denied = ReadSettingsCredential(StrL("OnlineApiKey"), settings->onlineApiKey, StrL("http://localhost:9332"));
        defer { FreeSecret(&denied); };
        if (len(denied) != 0) return false;
    }
    if (ProfileNeedsCredentialMigration(path)) return false;
    CredentialMigrationPlan again;
    return again.Prepare(path, ProtectSettingsSnapshot) && again.Commit() == CredentialMigrationResult::Unchanged;
}
#endif
#endif

bool SettingsRecoveryUnitTests() {
#if OS_WASM
    return true; // native locking and filesystem recovery are not available
#else
    TempStr path = GetTempFilePathTemp(StrL("settings-recovery-test-"));
    if (len(path) == 0) {
        return false;
    }
    TempStr lockPath = str::JoinTemp(path, StrL(".lock"));
    TempStr otherLockPath = str::JoinTemp(path, StrL(".other.lock"));
    TempStr backupPath = str::JoinTemp(path, StrL(".bak"));
    TempStr recoveryPath = str::JoinTemp(backupPath, StrL(".recovery"));
    defer {
        file::Delete(path);
        file::Delete(lockPath);
        file::Delete(otherLockPath);
        file::Delete(str::JoinTemp(path, StrL(".save.lock")));
        file::Delete(str::JoinTemp(otherLockPath, StrL(".save.lock")));
        file::Delete(backupPath);
        file::Delete(recoveryPath);
    };
    {
        SettingsProfileLock first;
        SettingsProfileLock unrelated;
        if (!first.Open(lockPath) || !first.Lock(false, true) || !unrelated.Open(otherLockPath) ||
            !unrelated.Lock(false, true)) {
            return false;
        }
        {
            SettingsProfileLock second;
            if (!second.Open(lockPath) || !second.Lock(false, true) || first.TryExclusive() || !first.locked ||
                !unrelated.TryExclusive() || !unrelated.ReturnToShared()) {
                return false;
            }
        }
        if (!first.TryExclusive() || !first.ReturnToShared()) {
            return false;
        }
    }

    {
        SettingsProfileLock writer;
        SettingsProfileLock peer;
        SettingsProfileLock unrelated;
        if (AcquireSettingsSaveLock(writer, path, 0) != SettingsSaveLockResult::Acquired ||
            AcquireSettingsSaveLock(peer, path, 30) != SettingsSaveLockResult::Busy ||
            AcquireSettingsSaveLock(unrelated, otherLockPath, 0) != SettingsSaveLockResult::Acquired ||
            !writer.Unlock() || !peer.Lock(true, false)) {
            return false;
        }
    }

    Str current = StrL("UiLanguage = en\n");
    Str snapshot = StrL("UiLanguage = de\n");
    Str malformed = StrL("FileStates [\n  [\n");
    auto equals = [](Str path, Str data) {
        return str::Eq(file::ReadFileWithArena(path, GetTempArena()), data);
    };
    if (!file::WriteFileAtomic(path, current) || !file::WriteFileAtomic(backupPath, snapshot) ||
        !file::WriteFileAtomic(recoveryPath, malformed)) {
        return false;
    }
    if (RestoreSettingsRecoveryFiles(path) != SettingsRecoveryResult::Failed || !equals(path, current) ||
        !equals(backupPath, snapshot) || !equals(recoveryPath, malformed)) {
        return false;
    }
    if (!file::WriteFileAtomic(path, malformed) || !file::WriteFileAtomic(recoveryPath, snapshot)) {
        return false;
    }
    if (RestoreSettingsRecoveryFiles(path) != SettingsRecoveryResult::Failed || !equals(path, malformed) ||
        !equals(backupPath, snapshot) || !equals(recoveryPath, snapshot)) {
        return false;
    }
    if (!file::WriteFileAtomic(path, current)) {
        return false;
    }
    if (RestoreSettingsRecoveryFiles(path) != SettingsRecoveryResult::Ok || !equals(path, snapshot) ||
        !equals(backupPath, current) || file::Exists(recoveryPath)) {
        return false;
    }
    SettingsProfileLock migrationLock;
    if (!migrationLock.Open(lockPath) || !migrationLock.Lock(true, false)) return false;
    if (!CredentialMigrationPlanUnitTest(path) || !CredentialSaveBoundaryUnitTest()) return false;
#if OS_WIN
    if (!NativeWindowsCredentialMigrationTest(path)) return false;
#endif
    return CredentialForgetPlanUnitTest(path);
#endif
}

FILETIME SettingsRecoveryTime() {
    TempStr path = str::JoinTemp(GetSettingsPathTemp(), StrL(".bak.recovery"));
    if (!file::Exists(path)) {
        return {};
    }
    return file::GetModificationTime(path);
}

TempStr SettingsRecoveryPromptText(FILETIME time) {
    u64 ticks = FileTimeToU64(time);
    TempStr date = ticks >= kFileTimeUnixEpoch
                       ? FormatPdfDateLocalTimeTemp((time_t)((ticks - kFileTimeUnixEpoch) / kFileTimeTicksPerSec))
                       : Str{};
    return fmt("%s\n%s\n\n%s", Tr("A protected settings backup was found."), date,
               Tr("Restoring will close SteadfastPDF. Start it again to use the recovered settings."));
}

Str SettingsRecoveryErrorMessage(SettingsRecoveryResult result) {
    switch (result) {
        case SettingsRecoveryResult::Busy:
            return Tr("Close all other SteadfastPDF instances using this settings profile and try again.");
        case SettingsRecoveryResult::Unverified:
            return Tr("The restored file could not be verified. The recovery copy was kept.");
        default:
            return Tr("The settings recovery operation failed. The recovery copy was kept.");
    }
}

static bool HasValidSettingsRecovery() {
    TempStr path = str::JoinTemp(GetSettingsPathTemp(), StrL(".bak.recovery"));
    Str data = file::ReadFile(path);
    defer { FreeSecret(&data); };
    return SettingsBytesHaveClosedBlocks(data);
}

bool CanOfferSettingsRecovery() {
#if OS_WASM
    return false;
#else
    return !gForTesting && !gDontSaveSettings && HasPermission(Perm::SavePreferences) && HasValidSettingsRecovery();
#endif
}

SettingsRecoveryResult CheckSettingsRecoveryExclusive() {
#if OS_WASM
    return SettingsRecoveryResult::Unavailable;
#else
    if (!CanOfferSettingsRecovery() || !gSettingsProfileLock.locked) {
        return SettingsRecoveryResult::Unavailable;
    }
    if (!gSettingsProfileLock.TryExclusive()) {
        return SettingsRecoveryResult::Busy;
    }
    return gSettingsProfileLock.ReturnToShared() ? SettingsRecoveryResult::Ok : SettingsRecoveryResult::Unavailable;
#endif
}

// Only invoked by an explicitly confirmed recovery/exit action. No calls
// from automatic session saving or file watcher reloads.
SettingsRecoveryResult ResolveSettingsRecovery(bool restore, FILETIME expectedTime) {
#if OS_WASM
    return SettingsRecoveryResult::Unavailable;
#else
    if (gForTesting || !HasPermission(Perm::SavePreferences) || !HasValidSettingsRecovery() ||
        !gSettingsProfileLock.locked) {
        return SettingsRecoveryResult::Unavailable;
    }
    if (!gSettingsProfileLock.TryExclusive()) {
        return SettingsRecoveryResult::Busy;
    }
    defer {
        if (!gSettingsProfileLock.ReturnToShared()) {
            logf("Settings profile coordination unavailable after recovery\n");
        }
    };
    TempStr path = GetSettingsPathTemp();
    TempStr recoveryPath = str::JoinTemp(path, StrL(".bak.recovery"));
    if (!FileTimeEq(file::GetModificationTime(recoveryPath), expectedTime) || !HasValidSettingsRecovery()) {
        return SettingsRecoveryResult::Unavailable;
    }
    if (!restore) {
        return file::Delete(recoveryPath) ? SettingsRecoveryResult::Ok : SettingsRecoveryResult::Failed;
    }
    // Ignore our own file watcher event. Old in-memory Settings must never
    // write over the restored file in the remainder of this process.
    WatchedFileSetIgnore(gWatchedSettingsFile, true);
    SettingsRecoveryResult result = RestoreSettingsRecoveryFiles(path);
    if (result == SettingsRecoveryResult::Failed) {
        WatchedFileSetIgnore(gWatchedSettingsFile, false);
        return SettingsRecoveryResult::Failed;
    }
    gSaveSettingsPending = false;
    gDontSaveSettings = true;
    UnregisterSettingsForFileChanges();
    return result;
#endif
}

static bool ProtectSettingsBackup(Str backupPath) {
    TempStr recoveryPath = str::JoinTemp(backupPath, StrL(".recovery"));
    if (file::Exists(recoveryPath)) {
        Str existing = file::ReadFile(recoveryPath);
        defer { FreeSecret(&existing); };
        return len(existing) > 0 && SettingsBytesHaveClosedBlocks(existing);
    }

    if (!file::Exists(backupPath)) {
        // There is no previous backup to protect.
        return true;
    }
    Str backup = file::ReadFile(backupPath);
    defer { FreeSecret(&backup); };
    if (len(backup) == 0) {
        // An existing but unreadable backup must not be overwritten.
        return false;
    }
    if (!SettingsBytesHaveClosedBlocks(backup)) {
        // There is no structurally complete backup to preserve. Leave it in
        // place now; a later complete settings file may become a new backup.
        logf("Existing settings backup has no complete structure\n");
        return true;
    }
    if (!ProtectCredentialCopy(&backup)) {
        logf("Settings backup contains a credential that is not yet protected; retained original backup\n");
        return false;
    }
    if (file::WriteFileAtomic(recoveryPath, backup, false)) {
        logf("Preserved settings backup for manual recovery\n");
        return true;
    }
    // A concurrent instance may have created it. The next save can retry.
    return false;
}

static bool gSettingsWriteWarningShown = false;

static void ReportSettingsWriteFailure(Str path) {
    // A blocked save must be visible, but periodic session saves must not
    // display the same warning repeatedly.
    if (!gSettingsWriteWarningShown && !gAppQuitting) {
        gSettingsWriteWarningShown = true;
        MaybeDelayedWarningNotification(fmt(Tr("Couldn't save '%s'").s, path));
    }
}

static bool SaveSettings(bool force, int lockWaitMs = 0);

#if !OS_WASM
static bool gSaveLockBusy = false;
static bool gSaveRetryNeeded = false;
static bool gSaveRetryQueued = false;
static int gSaveRetryAttempts = 0;
constexpr int kMaxSaveRetryAttempts = 30;

static void RetrySettingsSaveOnUiThread() {
    gSaveRetryQueued = false;
    if (gSaveRetryNeeded && gSettings && !gAppQuitting && !gDontSaveSettings && !gForTesting) {
        SaveSettings(false);
    }
}

static void WaitForSettingsSaveRetry() {
    // No settings data or UI access on the worker. At most one delayed
    // retry is queued; each attempt uses the current in-memory settings.
    SleepInMs(1000);
    uitask::Post(MkFunc0Void(RetrySettingsSaveOnUiThread), "SaveSettings");
}

static bool ScheduleSettingsSaveRetry() {
    if (gAppQuitting || gDontSaveSettings || gForTesting) return false;
    if (gSaveRetryQueued) return true;
    if (gSaveRetryAttempts >= kMaxSaveRetryAttempts) return false;
    gSaveRetryQueued = true;
    gSaveRetryAttempts++;
    ThreadHandle worker = StartThread(MkFunc0Void(WaitForSettingsSaveRetry), StrL("SettingsSaveRetry"));
    if (!worker) {
        gSaveRetryQueued = false;
        return false;
    }
    SafeCloseThreadHandle(&worker);
    return true;
}
#endif

// An editor, scanner or another reader can briefly block a save. Retry the
// complete transaction before warning; a transient failure must not mask
// an unrelated action notification. A persistent failure is still visible.
static void RetryOrReportSettingsWriteFailure(Str path) {
#if !OS_WASM
    gSaveRetryNeeded = true;
    bool queued = ScheduleSettingsSaveRetry();
    if (queued && gSaveRetryAttempts < 3) return;
#endif
    ReportSettingsWriteFailure(path);
}

static void SettingsWriteSucceeded() {
    gSettingsWriteWarningShown = false;
#if !OS_WASM
    gSaveRetryAttempts = 0;
#endif
}

static bool SaveSettings(bool force, int lockWaitMs) {
    gSaveSettingsPending = false;
#if !OS_WASM
    gSaveLockBusy = false;
    gSaveRetryNeeded = false;
#else
    (void)lockWaitMs;
#endif
    if (!force && gForTesting) {
        // started with -for-testing for ad-hoc testing: don't modify
        // the settings of the tester
        return true;
    }
    if (!force && gDontSaveSettings) {
        // if we are exiting the application by File->Exit,
        // OnMenuExit will have called SaveSettings() already
        // and we skip the call here to avoid saving incomplete session info
        // (because some windows might have been closed already)
        return true;
    }

    // don't save preferences without the proper permission
    if (!HasPermission(Perm::SavePreferences)) {
        return false;
    }
    logf("SaveSettings\n");

    TempStr path = GetSettingsPathTemp();
    ReportIf(len(path) == 0);
    if (len(path) == 0) {
        return false;
    }
    LOG_UI_BLOCKING_OP("SaveSettings '%s'", path);
#if !OS_WASM
    // Keep the read, backup rotation and primary replacement together for
    // participating readers. The lifetime profile lock still protects
    // recovery and credential migration. This does not merge independent
    // in-memory edits from different instances.
    SettingsProfileLock saveLock;
    SettingsSaveLockResult lockResult = gSettingsProfileLock.locked
        ? AcquireSettingsSaveLock(saveLock, path, lockWaitMs)
        : SettingsSaveLockResult::Unavailable;
    if (lockResult != SettingsSaveLockResult::Acquired) {
        gSaveLockBusy = lockResult == SettingsSaveLockResult::Busy;
        if (gSaveLockBusy) {
            logf("Settings save deferred: another instance holds the write lock\n");
        } else {
            logf("Settings save deferred: save coordination unavailable\n");
        }
        // Never bypass an unavailable lock, including on removable media.
        RetryOrReportSettingsWriteFailure(path);
        return false;
    }
#endif
    SyncSettingsForSerialize();
    // startup save is skipped under -for-testing, so the file can be missing
    // while these bytes still match the last in-memory snapshot
    bool missing = !file::Exists(path);
    Str prevPrefs = file::ReadFile(path);
    defer { FreeSecret(&prevPrefs); };
    // Distinguish an intentionally empty file from a read failure. Never
    // replace an existing unreadable nonempty settings file with defaults.
    if (!missing && len(prevPrefs) == 0 && file::GetSize(path) != 0) {
        logf("Settings save deferred: existing file unreadable\n");
        RetryOrReportSettingsWriteFailure(path);
        return false;
    }
    Str prefs = SerializeSettings(gSettings, prevPrefs, SerializeOpt::All);
    defer { FreeSecret(&prefs); };
    ReportIf(len(prefs) == 0);
    if (len(prefs) == 0) {
        return false;
    }
    CrashHandlerSetSettings(gSettings);
#if !OS_WASM
    CredentialSaveOutcome credentialOutcome;
    if (!PrepareCredentialSaveBytes(&prefs, prevPrefs, true, OS_WIN, credentialOutcome)) {
        static bool warnedBadCredentialSettings = false;
        if (!warnedBadCredentialSettings) {
            warnedBadCredentialSettings = true;
            MaybeDelayedWarningNotification(Tr("Settings could not be saved because their credential configuration is ambiguous or damaged."));
        }
        return false;
    }
    if (credentialOutcome.legacyRetained) {
        gLegacyMigrationPending = true;
        static bool warned = false;
        if (!warned) {
            warned = true;
            ShowLegacyCredentialMigrationWarning();
        }
    }
    if (credentialOutcome.sessionOnly) CredentialSessionOnlyWarning();
#endif

    if (!missing && (IsLastSavedPrefs(prefs) || (prevPrefs.len == prefs.len && str::Eq(prefs, prevPrefs)))) {
        RememberLastSavedPrefs(prefs);
        SettingsWriteSucceeded();
#if defined(SUMATRA_NG) && OS_WASM
        WasmPersistSettings(WasmSaveRequest::Retry);
#endif
        return true;
    }

    WatchedFileSetIgnore(gWatchedSettingsFile, true);
    defer { WatchedFileSetIgnore(gWatchedSettingsFile, false); };

    if (gSettings->createSettingsBackup) {
        TempStr backupPath = str::JoinTemp(path, StrL(".bak"));
        // Missing, empty, comment-only and incomplete primary files cannot
        // supply a useful backup. Preserve the previous good copy before
        // creating a fresh primary, including on the very first save.
        bool brokenSource = missing || !SettingsBytesHaveClosedBlocks(prevPrefs);
        if (brokenSource) {
            gSettingsBackupNeedsProtection = true;
        }
        if (gSettingsBackupNeedsProtection) {
            gSettingsBackupNeedsProtection = !ProtectSettingsBackup(backupPath);
            if (gSettingsBackupNeedsProtection) {
                logf("Settings backup protection pending; ordinary backup retained\n");
                // Do not publish a new primary over a missing/damaged one
                // if the old backup could not be protected. A restart
                // would otherwise lose the in-memory protection flag.
                if (brokenSource && file::Exists(backupPath)) {
                    RetryOrReportSettingsWriteFailure(path);
                    return false;
                }
            }
        }
        if (!brokenSource && !gSettingsBackupNeedsProtection) {
            // Never make another plaintext copy merely because the previous
            // on-disk settings were readable. Existing backups stay intact
            // if their replacement cannot be protected.
            if (!ProtectCredentialCopy(&prevPrefs)) {
                logf("Settings backup rotation deferred until credentials can be protected\n");
            } else if (!file::WriteFileAtomic(backupPath, prevPrefs)) {
                logf("Failed to create settings backup\n");
            }
        }
    }

    bool ok = file::WriteFileAtomic(path, prefs);
    if (ok) {
        RememberLastSavedPrefs(prefs);
        SettingsWriteSucceeded();
        gSettings->lastPrefUpdate = file::GetModificationTime(path);
        // Startup may have attempted to watch a still-missing file while
        // another writer held the lock. Subscribe after the delayed save.
        if (gSettingsWatchRequested && !gWatchedSettingsFile && !gAppQuitting) {
            RegisterSettingsForFileChanges();
        }
#if defined(SUMATRA_NG)
#if OS_WASM
        // the settings directory is MEMFS; a write only outlives the tab once
        // it is copied back to OPFS
        WasmPersistSettings();
#endif
#endif
    }
    if (!ok) {
        logf("Settings save deferred: primary replacement failed\n");
        RetryOrReportSettingsWriteFailure(path);
    }
    return ok;
}

static bool SaveSettings() {
    return SaveSettings(false);
}

static void SaveSettingsPosted() {
    if (!gSaveSettingsPending) {
        return;
    }
    gSaveSettingsPending = false;
    SaveSettings();
}

void ScheduleSaveSettings() {
    if (gSaveSettingsPending || gForTesting || gDontSaveSettings) {
        return;
    }
    if (!HasPermission(Perm::SavePreferences)) {
        return;
    }
    gSaveSettingsPending = true;
#if !OS_WASM
    // Coalesce changes made while another process is saving. The delayed
    // attempt will serialise the latest UI state, not an old snapshot.
    if (gSaveRetryQueued && gSaveRetryNeeded) return;
    if (gSaveRetryNeeded) gSaveRetryAttempts = 0; // a fresh UI save request
#endif
    auto fn = MkFunc0Void(SaveSettingsPosted);
    uitask::Post(fn, "SaveSettings");
}

// Last-window close and process exit cannot wait for the uitask:
// ShowWindow(SW_HIDE) can tear the window down first, and a fast
// ExitProcess never drains the queue.
static bool FlushPendingSettings() {
    bool pending = gSaveSettingsPending;
#if !OS_WASM
    pending |= gSaveRetryNeeded;
#endif
    return !pending || SaveSettings(false, 150);
}

void FlushScheduledSaveSettings() {
    FlushPendingSettings();
}

// An explicit quit may wait a little longer, but never indefinitely for
// another writer. The caller asks whether to quit without saving when
// coordination or temporary filesystem access fails.
bool SaveSettingsForExit() {
#if OS_WASM
    SaveSettings(false);
    return true;
#else
    // Share one wait budget between the writer lock and transient primary
    // file access failures. An editor or scanner may release the file
    // moments after the first failed attempt. Never bypass coordination.
    constexpr int waitMs = 500;
    u64 start = GetTickCount64();
    int remaining = waitMs;
    for (;;) {
        bool saved = SaveSettings(false, remaining);
        if (saved || !gSaveRetryNeeded) return true;
        u64 elapsed = GetTickCount64() - start;
        if (elapsed >= waitMs) break;
        SleepInMs(std::min(25, waitMs - (int)elapsed));
        elapsed = GetTickCount64() - start;
        if (elapsed >= waitMs) break;
        remaining = waitMs - (int)elapsed;
    }
    logf("Settings exit save still blocked\n");
    return false;
#endif
}

TempStr SettingsSaveExitPromptText() {
    TempStr failure = fmt(Tr("Couldn't save '%s'").s, GetSettingsPathTemp());
#if !OS_WASM
    if (gSaveLockBusy) {
        return fmt("%s\n\n%s\n\n%s?", failure,
                   Tr("Close all other SteadfastPDF instances using this settings profile and try again."),
                   Tr("Exit Application"));
    }
#endif
    return fmt("%s\n\n%s?", failure, Tr("Exit Application"));
}

// Settings aren't written on every change; this gets the current state, including
// the session, into the file. Still honors -for-testing and restricted use.
void SaveSettingsNow() {
    SaveSettings();
}

static bool MigrateLegacyMouseModeSetting(Str prefsData) {
    if (len(prefsData) == 0) {
        return false;
    }
    SquareTreeNode* root = ParseSquareTree(prefsData);
    if (!root) {
        return false;
    }
    Str modern = root->GetValue(StrL("MouseMode"));
    Str legacy = root->GetValue(StrL("DisableLeftDragPan"));
    bool migrate = str::IsNull(modern) && !str::IsNull(legacy);
    if (migrate && (str::EqI(legacy, StrL("true")) || str::Eq(legacy, StrL("1")))) {
        str::ReplaceWithCopy(&gSettings->mouseMode, StrL("select"));
    }
    delete root;
    return migrate;
}

// Older profiles may contain inherited automatic approval defaults. The new
// master switch requires fresh consent; do not silently restore unsafe bypass
// flags when somebody first enables AI after upgrading.
static bool MigrateAIOptInSettings(Str prefsData) {
    if (len(prefsData) == 0) return false;
    SquareTreeNode* root = ParseSquareTree(prefsData);
    if (!root) return false;
    bool legacy = str::IsNull(root->GetValue(StrL("EnableAI")));
    delete root;
    if (!legacy) return false;
    bool changed = gSettings->claudeCode.skipPermissions || gSettings->grokBuild.alwaysApprove ||
                   gSettings->codexBuild.skipSandbox || gSettings->antiGravity.autoApprove ||
                   gSettings->customAI.includeCurrentPage;
    gSettings->claudeCode.skipPermissions = false;
    gSettings->grokBuild.alwaysApprove = false;
    gSettings->codexBuild.skipSandbox = false;
    gSettings->antiGravity.autoApprove = false;
    gSettings->customAI.includeCurrentPage = false;
    return changed;
}

bool LoadSettings() {
    RegisterSettingsProfileUse();
    ReportIf(gSettings);

    auto timeStart = TimeGet();

    Settings* gprefs = nullptr;
    TempStr settingsPath = GetSettingsPathTemp();
    bool settingsMigrated = false;
#if !OS_WASM
    static bool credentialMigrationAttempted = false;
    bool offerCredentialMigration = false;
    if (!gForTesting && !gDontSaveSettings && HasPermission(Perm::SavePreferences) && len(gInMemoryPrefs) == 0) {
        bool firstMigration = !credentialMigrationAttempted;
        credentialMigrationAttempted = true;
        bool previouslyPending = gLegacyMigrationPending;
        gLegacyMigrationPending = ProfileNeedsCredentialMigration(settingsPath);
#if OS_WIN
        if (firstMigration && gLegacyMigrationPending) {
            auto migration = MigrateWindowsCredentialFiles(settingsPath);
            gLegacyMigrationPending = migration != CredentialMigrationResult::Unchanged &&
                                      migration != CredentialMigrationResult::Rewritten;
        }
#endif
        offerCredentialMigration = gLegacyMigrationPending && (firstMigration || !previouslyPending);
    }
#endif
    {
        bool fromMemory = len(gInMemoryPrefs) > 0;
        Str prefsData = fromMemory ? gInMemoryPrefs : file::ReadFile(settingsPath);
        gInMemoryPrefs = {};

        gSettings = NewSettings(prefsData);
        ReportIf(!gSettings);
        gprefs = gSettings;
        settingsMigrated = MigrateDocumentColorsFollowThemeSetting(prefsData);
        settingsMigrated |= MigrateLegacyMouseModeSetting(prefsData);
        settingsMigrated |= MigrateAIOptInSettings(prefsData);
        if (gOfflinePolicyFirstLoad) {
            gOfflinePolicyFirstLoad = false;
            if (ProcessOfflineMode() && !gprefs->offlineMode) {
                gprefs->offlineMode = true;
                settingsMigrated = true;
            }
        }
        settingsMigrated |= MigrateToolbarSettings(prefsData);
        if (len(gSettings->toolbarShowReadAloud)) {
            Str legacy = gSettings->toolbarShowReadAloud;
            bool show = str::EqI(legacy, StrL("true")) || str::Eq(legacy, StrL("1"));
            MigrateReadAloudToolbar(show);
            str::Free(gSettings->toolbarShowReadAloud);
            gSettings->toolbarShowReadAloud = {};
            settingsMigrated = true;
        }
        settingsMigrated |= MigrateLegacyFileTime(&gSettings->timeOfLastUpdateCheck);
        // An in-memory reload after a deferred save must not pretend that
        // those bytes were written to disk. Otherwise the eventual retry
        // would skip the write as an apparently unchanged snapshot.
        if (!fromMemory) RememberLastSavedPrefs(prefsData);
        FreeSecret(&prefsData);
    }
    if (MigrateRenamedThemeNames()) {
        // the file still named a theme we dropped; save so it stops doing that
        settingsMigrated = true;
    }

    // takes effect for PDFs loaded after this (startup, and on settings reload)
    EngineMupdfSetDisableJavaScript(gSettings->disableJavaScript);
    EngineMupdfSetAllowExternalImages(gSettings->allowExternalImages);
    EngineMupdfSetAutoHeadingToc(gSettings->autoGenerateTOC);
    auto authorVisibility =
        gSettings->showAnnotationAuthorInTooltip ? AnnotAuthorVisibility::Show : AnnotAuthorVisibility::Hide;
    EngineMupdfSetAnnotAuthorInTooltip(authorVisibility);
    SetEngineeringDrawingEnhanceMode(gSettings->engineeringDrawingEnhance);
    SetShowLineWeights(gSettings->showLineWeights);
    ExplorerQuickLookApplyFromSettings();

    if (trans::ValidateLangCode(gprefs->uiLanguage)) {
        SetCurrentLang(gprefs->uiLanguage);
    } else {
        // guess the ui language on first start. Tests check English text, so
        // they don't follow the Windows language unless they set UiLanguage
        str::ReplaceWithCopy(&gprefs->uiLanguage, gForTesting ? StrL("en") : trans::DetectUserLang());
    }

#if !OS_WASM
    if (offerCredentialMigration) ShowLegacyCredentialMigrationWarning();
#endif
    gprefs->lastPrefUpdate = file::GetModificationTime(settingsPath);
    // make sure that zoom levels are in the order expected by DisplayModel
    VecSort(*gprefs->zoomLevels, cmpFloat);
    while (len(*gprefs->zoomLevels) > 0 && (*gprefs->zoomLevels)[0] < kZoomMin) {
        VecRemoveAt(*gprefs->zoomLevels, 0);
    }
    while (len(*gprefs->zoomLevels) > 0 && VecLast(*gprefs->zoomLevels) > kZoomMaxAllowed) {
        VecPop(*gprefs->zoomLevels);
    }
    // the largest level the user listed is the largest zoom we allow (issue
    // #1195). Must come before any zoom is parsed, as it decides which are valid
    kZoomMax = kZoomMaxDefault;
    if (len(*gprefs->zoomLevels) > 0) {
        kZoomMax = std::max(kZoomMax, VecLast(*gprefs->zoomLevels));
    }

    gprefs->defaultDisplayModeEnum = DisplayModeFromString(gprefs->defaultDisplayMode, DisplayMode::Automatic);
    gprefs->defaultZoomFloat = ZoomFromString(gprefs->defaultZoom, kZoomActualSize);
    ReportIf(!IsValidZoom(gprefs->defaultZoomFloat));
    if (gprefs->imageUI.defaultZoom) {
        gprefs->imageUI.defaultZoomFloat = ZoomFromString(gprefs->imageUI.defaultZoom, 0);
    }
    if (gprefs->comicBookUI.defaultZoom) {
        gprefs->comicBookUI.defaultZoomFloat = ZoomFromString(gprefs->comicBookUI.defaultZoom, 0);
    }

    int week = GetWeekCount();
    i64 weekDiff = (i64)week - gprefs->openCountWeek;
    gprefs->openCountWeek = week;
    // Age the count by cutting it in half for each elapsed week.
    for (FileState* fs : *gprefs->fileStates) {
        setMin(fs->openCount, 0);
        if (weekDiff >= 31) {
            fs->openCount = 0;
        } else if (weekDiff > 0) {
            fs->openCount >>= (int)weekDiff;
        }
    }

    // sanitize WindowMargin and PageSpacing values
    // https://github.com/sumatrapdfreader/sumatrapdf/issues/1899
    ClampNonNegative(gprefs->fixedPageUI.windowMargin);
    ClampNonNegative(gprefs->comicBookUI.windowMargin);
    ClampNonNegative(gprefs->fixedPageUI.pageSpacing);
    ClampNonNegative(gprefs->comicBookUI.pageSpacing);
    // 0 means "not set, use system DPI"; users have been seen setting -1,
    // which would propagate as a negative DPI and break zoom calculations
    setMin(gprefs->customScreenDPI, 0);
    setMin(gprefs->tabWidth, 60);
    setMin(gprefs->sidebarDx, 0);
    setMin(gprefs->tocDy, 0);
    setMin(gprefs->treeFontSize, 0);
    if (gprefs->toolbarSize == 0) {
        gprefs->toolbarSize = 18; // same as the ToolbarSize default in gen-settings.ts
    }
    setMinMax(gprefs->toolbarSize, 8, 64);
    setMinMax(gprefs->annotations.freeTextOpacity, 0, 100);
    setMinMax(gprefs->saveMemory, 0, 100);
#if !defined(SUMATRA_NG) && OS_WIN
    setMinMax(gprefs->saveSessionInterval, 0, kSaveSessionIntervalMax);
#endif

    if (SeqStrIndexIS(gScrollbarModeNames, gprefs->scrollbars) < 0) {
        str::ReplaceWithCopy(&gprefs->scrollbars, StrL("windows"));
    }

    SyncLegacyToolbarSettings();

    if (SeqStrIndexIS(gToolbarPositionNames, gprefs->toolbarPosition) < 0) {
        str::ReplaceWithCopy(&gprefs->toolbarPosition, StrL("top"));
    }

    if (len(gprefs->treeFontName) == 0) {
        str::ReplaceWithCopy(&gprefs->treeFontName, StrL("automatic"));
    }

    // drop file states without a path: they can't be opened, found by path
    // or shown as a thumbnail, so they're useless and would render as blank
    // thumbnails on the home page
    {
        Vec<FileState*>* fileStates = gprefs->fileStates;
        for (int i = len(*fileStates) - 1; i >= 0; i--) {
            FileState* fs = (*fileStates)[i];
            if (len(fs->filePath) == 0) {
                VecRemoveAt(*fileStates, i);
                DeleteFileState(fs);
            }
        }
    }
    FileHistorySetStates(gprefs->fileStates);
    {
        Str fontName = EbookFontNameFromSetting(gprefs->eBookUI.fontName);
        if (len(fontName) == 0) {
            fontName = StrL("Georgia");
        }
        float fontSize = gprefs->eBookUI.fontSize;
        if (fontSize <= 0) {
            fontSize = 8.f;
        }
        SetDefaultEbookFont(fontName, fontSize);
        SetDefaultChmFont(EbookFontNameFromSetting(gprefs->chmUI.fontName));
        auto& md = gprefs->markdownUI;
        auto& html = gprefs->htmlUI;
        SetWebDocStyles({md.fontName, md.fontSize, md.lineSpacing, md.maxContentWidth, md.preserveLineBreaks},
                        {html.fontName, html.fontSize, html.lineSpacing});
    }

#if !defined(SUMATRA_NG)
    ResetCachedFonts();
#endif

    RebuildSettingsCommands();
    SetCurrentThemeFromSettings();
    ApplySettingsToOpenWindows();
    bool readAloudVoiceCleared = ApplyReadAloudVoiceFromSettings();

    bool needsSave = !file::Exists(settingsPath) || readAloudVoiceCleared || settingsMigrated;
    if (needsSave) {
        SaveSettings();
    }

    CrashHandlerSetSettings(gSettings);

    logf("LoadSettings('%s') took %.2f ms\n", settingsPath, TimeSinceInMs(timeStart));
    return true;
}

// Also used when the editor changes the theme list or command names.
void RebuildSettingsCommands() {
    // re-create commands
    FreeCustomCommands();
    // Note: some are also created in ReCreateSumatraAcceleratorTable()
    CreateZoomCommands();
    CreateThemeCommands();
    CreateMouseModeCommands();
    CreateToolbarModeCommands();
    CreateExternalViewersCommands();
    CreateSelectionHandlerCommands();
    CreateTextSnippetCommands();
    CreateStampCommands();
    CreateCustomShortcuts();

    // re-create accelerators
    FreeAcceleratorTables();
    CreateSumatraAcceleratorTable();
}

// refresh the preferences when a different SumatraPDF process saves them
// or if they are edited by the user using a text editor
#if !defined(SUMATRA_NG)
// a reload that waits for document load threads to finish
static bool gReloadDeferred = false;
static bool gReloadDeferredForce = false;

#endif
static void ReloadSettings(bool force = false) {
#if !defined(SUMATRA_NG)
    // load threads read gSettings and file history; freeing them under a
    // running load crashed LoadDocumentAsync
    if (AreLoadThreadsActive()) {
        gReloadDeferred = true;
        gReloadDeferredForce |= force;
        return;
    }

#endif
    TempStr settingsPath = GetSettingsPathTemp();
    if (len(gInMemoryPrefs) == 0 && !file::Exists(settingsPath)) {
        return;
    }

    // make sure that the settings file is readable - else wait
    // a short while to prevent accidental data loss
    // this is triggered when e.g. saving the file with VS Code
    bool ok = len(gInMemoryPrefs) > 0;
    Str prefsData{};
    for (int i = 0; !ok && i < 5; i++) {
        FreeSecret(&prefsData);
        prefsData = file::ReadFile(settingsPath);
        if (prefsData.len > 0) {
            ok = true;
            break;
        }
        logf("ReloadSettings: failed to load '%s', i=%d\n", settingsPath, i);
        SleepInMs(200);
    }
    if (!ok) {
        FreeSecret(&prefsData);
        return;
    }

    if (!force && IsLastSavedPrefs(prefsData)) {
        if (gSettings) {
            gSettings->lastPrefUpdate = file::GetModificationTime(settingsPath);
        }
        FreeSecret(&prefsData);
        return;
    }

    FILETIME time = file::GetModificationTime(settingsPath);
    if (!force && gSettings && FileTimeEq(time, gSettings->lastPrefUpdate)) {
        FreeSecret(&prefsData);
        return;
    }
    FreeSecret(&prefsData);

    TempStr uiLanguage = str::DupTemp(gSettings->uiLanguage);
    TempStr thumbnailsType = str::DupTemp(gSettings->thumbnailsType);

    // FileState* in the cache and chrome die with CleanUpSettings()
    // (crash 8c34d7eda). LoadSettings() rebuilds both; do not destroy after.
    HomePageInvalidateLayoutCache();
#if !defined(SUMATRA_NG)
    for (MainWindow* win : gWindows) {
        if (win->IsCurrentTabAbout()) {
            win->DeleteToolTip();
            HomePageDestroyChrome(win);
        }
    }
#endif

    FileHistorySetStates(nullptr);
    // no cache trim until LoadSettings() restores it: reading the file
    // allocates and the trim's canFree callbacks read gSettings
    AtomicIntSet(&gSaveMemory, 0);
    CleanUpSettings();

    ok = LoadSettings();
    ReportIf(!ok || !gSettings);

    if (!str::Eq(uiLanguage, gSettings->uiLanguage)) {
        SetCurrentLanguageAndRefreshUI(gSettings->uiLanguage);
    }

    ReloadSettingsUpdateWindows();

    UpdateDocumentColors();
    UpdateFixedPageScrollbarsVisibility();
#if defined(SUMATRA_NG)
    ReRegisterGlobalHotkeys();
#endif
    if (!str::EqI(thumbnailsType, gSettings->thumbnailsType)) {
        OnThumbnailsTypeChanged();
    }
}

void CleanUpSettings() {
    ++gCredentialProfileGeneration;
    CancelPdfCredentialWork();
#if !defined(SUMATRA_NG) && OS_WIN
    if (gSaveSessionTimerId) {
        KillTimer(nullptr, gSaveSessionTimerId);
        gSaveSessionTimerId = 0;
    }
    gSaveSessionInterval = 0;
#endif
    DeleteSettings(gSettings);
    gSettings = nullptr;
}

void ForceReloadSettings() {
    bool canSave = !gForTesting && !gDontSaveSettings && HasPermission(Perm::SavePreferences);
    if (canSave && FlushPendingSettings()) {
        // A pending scheduled save reached the file before we re-read it.
        ReloadSettings(true);
        return;
    }

    // A current change must also take effect if a save was deferred, failed
    // or is forbidden. Re-reading the older file would discard it (including
    // privacy switches). Keep the existing retry pending and reload the
    // current settings from memory rather than undoing the user's choice.
    SyncSettingsForSerialize();
    Str prevPrefs = file::ReadFile(GetSettingsPathTemp());
    defer { FreeSecret(&prevPrefs); };
    FreeSecret(&gInMemoryPrefs);
    gInMemoryPrefs = SerializeSettings(gSettings, prevPrefs, SerializeOpt::All);
    ReloadSettings(true);
}

#if !defined(SUMATRA_NG)
void ReloadDeferredSettings() {
    if (!gReloadDeferred || AreLoadThreadsActive()) {
        return;
    }
    bool force = gReloadDeferredForce;
    gReloadDeferred = false;
    gReloadDeferredForce = false;
    ReloadSettings(force);
}
#endif

static void ReloadSettingsFromWatcher() {
    if (gDontSaveSettings && !gWatchedSettingsFile) {
        return;
    }
    ReloadSettings(false);
}

static void SchedulePrefsReload() {
    auto fn = MkFunc0Void(ReloadSettingsFromWatcher);
    uitask::Post(fn, "TaskReloadSettings");
}

// Write the file when it does not exist yet, then open it in the default
// .txt app (ShellExecute on Windows, open / xdg-open on macOS and Linux).
void OpenSettingsFile() {
    if (!CanAccessDisk()) {
        return;
    }
    TempStr path = GetSettingsPathTemp();
    if (len(path) == 0) {
        return;
    }
    if (!file::Exists(path)) {
        if (!SaveSettings(true) || !file::Exists(path)) {
            logf("OpenSettingsFile: could not create '%s'\n", path);
            return;
        }
        // subscribe failed at startup because the file was not there yet
        if (!gWatchedSettingsFile) {
            RegisterSettingsForFileChanges();
        }
    }
    LaunchFileIfExists(path);
}

void RegisterSettingsForFileChanges() {
    if (!HasPermission(Perm::SavePreferences)) {
        return;
    }

    ReportIf(gWatchedSettingsFile); // only call me once
    gSettingsWatchRequested = true;
    TempStr path = GetSettingsPathTemp();
    auto fn = MkFunc0Void(SchedulePrefsReload);
    gWatchedSettingsFile = FileWatcherSubscribe(path, fn, true);
}

void UnregisterSettingsForFileChanges() {
    gSettingsWatchRequested = false;
    FileWatcherUnsubscribe(gWatchedSettingsFile);
    gWatchedSettingsFile = nullptr;
}

constexpr int kMinFontSize = 9;

// Annotations.PopupFontSize, used as-is at every dpi; 0 when not set
int GetAnnotPopupFontSize() {
    int fntSize = gSettings->annotations.popupFontSize;
    return fntSize >= kMinFontSize ? fntSize : 0;
}

// UIFontSize; 0 when not set and the platform's default applies
int GetUserUiFontSize() {
    int fntSize = gSettings->uIFontSize;
    return fntSize >= kMinFontSize ? fntSize : 0;
}

// TreeFontSize, else UIFontSize; 0 when neither is set
int GetUserTreeFontSize() {
    int fntSize = gSettings->treeFontSize;
    return fntSize >= kMinFontSize ? fntSize : GetUserUiFontSize();
}

#if !defined(SUMATRA_NG)
// metrics for an explicit DPI (system dpi when GetNonClientMetricsForDpi fails)
static void GetNonClientMetricsForDpiValue(int dpi, NONCLIENTMETRICS* ncm) {
    if (dpi <= 0) {
        dpi = 96;
    }
    if (!GetNonClientMetricsForDpi(dpi, ncm)) {
        ncm->cbSize = sizeof(*ncm);
        SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(*ncm), ncm, 0);
    }
}

// Font size follows the current layout DPI (dpiX/dpiY), so UI text scales
// when a window is moved to a monitor with a different scale factor.
// A user-set UIFontSize is used as-is at every dpi.
int GetAppMenuFontSizeForDpi(int dpi) {
    if (gSettings->uIFontSize >= kMinFontSize) {
        return gSettings->uIFontSize;
    }
    NONCLIENTMETRICS ncm{};
    GetNonClientMetricsForDpiValue(dpi, &ncm);
    return std::abs(ncm.lfMenuFont.lfHeight);
}

int GetAppFontSizeForDpi(int dpi) {
    auto fntSize = gSettings->uIFontSize;
    if (fntSize < kMinFontSize) {
        // match the menu font so tabs/toolbar text scale like native menus
        fntSize = GetAppMenuFontSizeForDpi(dpi);
    }
    return fntSize;
}

int GetAppFontSize() {
    return GetAppFontSizeForDpi(DpiGet());
}

PlatformFont* GetAppFontForDpi(int dpi) {
    UiFontsAtDpi* fonts = GetUiFontsAtDpi(dpi);
    if (fonts->appFont) {
        return fonts->appFont;
    }
    fonts->appFont = GetUserGuiFont(StrL("auto"), GetAppFontSizeForDpi(dpi));
    return fonts->appFont;
}

PlatformFont* GetAppFont() {
    return GetAppFontForDpi(DpiGet());
}

constexpr int kMinBiggerFontSize = 14;

// if user provided font size, we use that
// otherwise we return 1.2x of default font size but no smaller than 14
static int GetAppBiggerFontSizeForDpi(int dpi) {
    int fntSize = gSettings->uIFontSize;
    if (fntSize < kMinFontSize) {
        fntSize = GetAppMenuFontSizeForDpi(dpi);
        fntSize = (fntSize * 12) / 10;
        fntSize = std::max(fntSize, kMinBiggerFontSize);
    }
    return fntSize;
}

PlatformFont* GetAppBiggerFontForDpi(int dpi) {
    UiFontsAtDpi* fonts = GetUiFontsAtDpi(dpi);
    if (fonts->biggerAppFont) {
        return fonts->biggerAppFont;
    }
    fonts->biggerAppFont = GetUserGuiFont({}, GetAppBiggerFontSizeForDpi(dpi));
    return fonts->biggerAppFont;
}

PlatformFont* GetAppBiggerFont() {
    return GetAppBiggerFontForDpi(DpiGet());
}

PlatformFont* GetAnnotPopupFontForDpi(int dpi) {
    int fntSize = GetAnnotPopupFontSize();
    if (fntSize == 0) {
        return GetAppFontForDpi(dpi);
    }
    return GetUserGuiFont(StrL("auto"), fntSize);
}

PlatformFont* GetAppTreeFontExForDpi(int dpi, bool bold, bool italic) {
    int idx = (bold ? 1 : 0) | (italic ? 2 : 0);
    UiFontsAtDpi* fonts = GetUiFontsAtDpi(dpi);
    if (fonts->treeFontEx[idx]) {
        return fonts->treeFontEx[idx];
    }
    int fntSize = gSettings->treeFontSize;
    if (fntSize < kMinFontSize) {
        fntSize = gSettings->uIFontSize;
    }
    if (fntSize < kMinFontSize) {
        fntSize = GetAppMenuFontSizeForDpi(dpi);
    }
    Str fntNameUser = gSettings->treeFontName;
    fonts->treeFontEx[idx] = GetUserGuiFontEx(fntNameUser, fntSize, bold, italic);
    return fonts->treeFontEx[idx];
}

PlatformFont* GetAppTreeFontForDpi(int dpi) {
    return GetAppTreeFontExForDpi(dpi, false, false);
}

PlatformFont* GetAppTreeFont() {
    return GetAppTreeFontEx(false, false);
}

PlatformFont* GetAppTreeFontEx(bool bold, bool italic) {
    return GetAppTreeFontExForDpi(DpiGet(), bold, italic);
}

PlatformFont* GetAppSidebarLabelFontForDpi(int dpi) {
    UiFontsAtDpi* fonts = GetUiFontsAtDpi(dpi);
    if (fonts->sidebarLabelFont) {
        return fonts->sidebarLabelFont;
    }
    fonts->sidebarLabelFont = GetUserGuiFontEx({}, GetAppBiggerFontSizeForDpi(dpi), true, false);
    return fonts->sidebarLabelFont;
}

PlatformFont* GetAppSidebarLabelFont() {
    return GetAppSidebarLabelFontForDpi(DpiGet());
}

// Use a single face for the translated label and its Latin access key. Some
// system menu fonts fall back to much smaller glyphs for these scripts (#6735).
static Str PreferredMenuFont(Str lang) {
    if (str::Eq(lang, StrL("am")) || str::Eq(lang, StrL("he")) || str::Eq(lang, StrL("ka"))) {
        return StrL("Segoe UI");
    }
    if (str::Eq(lang, StrL("mm"))) {
        return StrL("Myanmar Text");
    }
    if (str::Eq(lang, StrL("th"))) {
        return StrL("Leelawadee UI");
    }
    if (str::Eq(lang, StrL("bn")) || str::Eq(lang, StrL("hi")) || str::Eq(lang, StrL("ml")) ||
        str::Eq(lang, StrL("ne")) || str::Eq(lang, StrL("pa")) || str::Eq(lang, StrL("sat")) ||
        str::Eq(lang, StrL("si")) || str::Eq(lang, StrL("ta"))) {
        return StrL("Nirmala UI");
    }
    return {};
}

PlatformFont* GetAppMenuFontForDpi(int dpi) {
    Str face = PreferredMenuFont(trans::GetCurrentLangCode());
    if (len(face) > 0) {
        // GDI silently substitutes another face when the requested font is missing.
        auto* font = GetUserGuiFont(face, GetAppMenuFontSizeForDpi(dpi));
        AutoReleaseDC dc(nullptr);
        if (font && dc) {
            ScopedSelectFont selected(dc, font->GetHFont());
            WCHAR actual[LF_FACESIZE]{};
            if (GetTextFaceW(dc, dimof(actual), actual) && str::EqI(ToUtf8Temp(WStr(actual)), face)) {
                return font;
            }
        }
    }
    UiFontsAtDpi* fonts = GetUiFontsAtDpi(dpi);
    if (fonts->appMenuFont) {
        return fonts->appMenuFont;
    }
    NONCLIENTMETRICS ncm{};
    GetNonClientMetricsForDpiValue(dpi, &ncm);
    int fntSize = GetAppMenuFontSizeForDpi(dpi);
    ncm.lfMenuFont.lfHeight = -fntSize;
    fonts->appMenuFont = GetPlatformFont(CreateFontIndirectW(&ncm.lfMenuFont));
    return fonts->appMenuFont;
}

PlatformFont* GetAppMenuFont() {
    return GetAppMenuFontForDpi(DpiGet());
}

bool IsMenuFontSizeDefault() {
    auto fntSize = gSettings->uIFontSize;
    return fntSize < kMinFontSize;
}
#endif

TempStr ZoomLevelStr(float zoom) {
    if (zoom == kZoomFitPage) {
        return Tr("Fit Page");
    }
    if (zoom == kZoomFitWidth) {
        return Tr("Fit Width");
    }
    if (zoom == kZoomFitHeight) {
        return Tr("Fit Height");
    }
    if (zoom == kZoomFitContent) {
        return Tr("Fit Content");
    }
    if (zoom == kZoomFitVisible) {
        return Tr("Fit Visible");
    }
    if (zoom == kZoomShrinkToFit) {
        return Tr("Shrink To Fit");
    }
    if (zoom == kZoomFitByOrientation) {
        return Tr("Fit by Orientation");
    }
    if (zoom == 0 || !isfinite(zoom)) {
        return StrL("-");
    }
    return fmt("%.f%%", zoom);
}

// A zoom edit's text: one of levels by name, or a typed number clamped to the
// zoom range. Empty, unreadable or a 0 level gives fallback.
float ParseZoomText(Str text, const Vec<float>& levels, float fallback) {
    for (float z : levels) {
        if (str::EqI(text, ZoomLevelStrExact(z))) {
            return z == 0 ? fallback : z;
        }
    }
    if (len(text) == 0) {
        return fallback;
    }
    float zoom = (float)atof(CStrTemp(text));
    if (zoom == 0 || !isfinite(zoom)) {
        return fallback;
    }
    return limitValue(zoom, kZoomMin, kZoomMax);
}

// A level as a list of them should offer it: a fit mode by name, a percentage
// exactly. ZoomLevelStr() rounds, which is right for "Zoom: 137%" in the corner
// of the window but turns the 12.5% level into a row saying "12%".
TempStr ZoomLevelStrExact(float zoom) {
    if (zoom <= 0) {
        return ZoomLevelStr(zoom);
    }
    return fmt("%g%%", zoom);
}

// clang-format off
static float gZoomLevels[] = {
    kZoomFitPage,
    kZoomFitWidth,
    kZoomFitHeight,
    kZoomFitByOrientation,
    kZoomFitContent,
    kZoomFitVisible,
    kZoomShrinkToFit,
    6400.0,
    3200.0,
    1600.0,
    800.0,
    400.0,
    200.0,
    150.0,
    125.0,
    100.0,
    50.0,
    25.0,
    12.5,
    8.33f
};
static float gZoomLevelsChm[] = {
    800.0,
    400.0,
    200.0,
    150.0,
    125.0,
    100.0,
    50.0,
    25.0,
};
// clang-format on

// "#ff0000 #00ff00 ..." => list of colors. maxColors of 0 means no limit
void ParseColorList(Str s, Vec<Color>& out, int maxColors) {
    while (Str token = str::NextWord(s)) {
        if (maxColors != 0 && len(out) >= maxColors) {
            break;
        }
        ParsedColor parsed;
        ParseColor(parsed, token);
        if (parsed.parsedOk) {
            VecAppend(out, parsed.col);
        }
    }
}

TempStr SerializeColorList(const Vec<Color>& colors) {
    str::Builder buf;
    for (Color col : colors) {
        if (len(buf) > 0) {
            buf.AppendChar(' ');
        }
        buf.Append(SerializeColorTemp(col));
    }
    return ToStrTemp(buf);
}

// Fit/preset zoom values for the zoom combo (Settings) and Custom Zoom dialog.
void CollectZoomLevels(Vec<float>& out, bool forChm) {
    VecReset(out);
    auto* customZoomLevels = gSettings->zoomLevels;
    int n = customZoomLevels ? len(*customZoomLevels) : 0;
    if (n > 0) {
        if (!forChm) {
            for (int i = 0; i < 4; i++) {
                VecAppend(out, gZoomLevels[i]);
            }
        }
        float maxZoom = forChm ? 800 : kZoomMax;
        float minZoom = forChm ? 16 : kZoomMin;
        for (int i = 0; i < n; i++) {
            float zl = (*customZoomLevels)[n - i - 1]; // largest first
            if (zl >= minZoom && zl <= maxZoom) {
                VecAppend(out, zl);
            }
        }
        return;
    }
    float* zoomLevels = forChm ? gZoomLevelsChm : gZoomLevels;
    n = forChm ? dimofi(gZoomLevelsChm) : dimofi(gZoomLevels);
    for (int i = 0; i < n; i++) {
        VecAppend(out, zoomLevels[i]);
    }
}

Settings* gSettings = nullptr;

// leaves a user can edit by path: the scalar types and compact structs.
// Arrays, pointer sub-structs and internal fields are skipped
static void CollectSettingFieldsInStruct(Vec<SettingField>& out, const StructInfo* info, int baseOffset, Str prefix,
                                         bool forAdvancedDialog) {
    const char* fieldName = info->fieldNames;
    const char* fieldComment = info->fieldComments; // parallel to fieldNames
    for (u16 i = 0; i < info->fieldCount; i++) {
        const FieldInfo& field = info->fields[i];
        Str fname(fieldName);
        fieldName += len(fname) + 1;
        Str comment;
        if (fieldComment) {
            comment = Str(fieldComment);
            fieldComment += len(comment) + 1;
        }
        // The three privacy choices may be edited only in an explicit settings
        // dialog. Internal and secret fields otherwise remain hidden, including
        // the generic command palette's immediate setting actions.
        bool privacyChoice = !OS_WASM && forAdvancedDialog && len(prefix) == 0 &&
                             (str::Eq(fname, StrL("OfflineMode")) || str::Eq(fname, StrL("EnableAI")) ||
                              str::Eq(fname, StrL("EnableOnlineTranslation")));
        if ((field.internal && !privacyChoice) || field.secret || field.type == SettingType::Comment ||
            field.offset == (size_t)-1) {
            continue;
        }
        int offset = baseOffset + (int)field.offset;
        TempStr path = len(prefix) > 0 ? fmt("%s.%s", prefix, fname) : str::DupTemp(fname);
        if (!SettingsAIEnabled() && len(prefix) == 0 &&
            (str::Eq(fname, StrL("ClaudeCode")) || str::Eq(fname, StrL("GrokBuild")) ||
             str::Eq(fname, StrL("CodexBuild")) || str::Eq(fname, StrL("AntiGravity")) ||
             str::Eq(fname, StrL("CustomAI")) || str::Eq(fname, StrL("AIChat")) ||
             str::Eq(fname, StrL("TranslateClaudeModel")))) {
            continue;
        }
        if (!SettingsAIEnabled() && !SettingsOnlineTranslationEnabled() && len(prefix) == 0 &&
            str::Eq(fname, StrL("TranslateToLang"))) {
            continue;
        }
        switch (field.type) {
            case SettingType::Struct:
                CollectSettingFieldsInStruct(out, (const StructInfo*)field.value, offset, path, forAdvancedDialog);
                break;
            case SettingType::Bool:
            case SettingType::Int:
            case SettingType::Float:
            case SettingType::String:
            case SettingType::Color:
            case SettingType::Compact: {
                SettingField sf;
                sf.path = path;
                sf.comment = comment;
                sf.field = &field;
                sf.offset = offset;
                VecAppend(out, sf);
                break;
            }
            default:
                break;
        }
    }
}

void CollectSettingFields(Vec<SettingField>& out, bool forAdvancedDialog) {
    if (!gSettings) {
        return;
    }
    CollectSettingFieldsInStruct(out, &gSettingsInfo, 0, {}, forAdvancedDialog);
}

// the layout is fixed at compile time, so an offset stays valid across the
// reload that replaces gSettings
u8* SettingFieldPtr(int offset) {
    return (u8*)gSettings + offset;
}

// Walk setting metadata for the field matching name (case-insensitive leaf or
// full dotted path), whatever its type.
static bool FindSettingInStruct(const StructInfo* info, u8* base, Str prefix, Str name, SettingType* typeOut,
                                u8** ptrOut) {
    const char* fieldName = info->fieldNames;
    for (u16 i = 0; i < info->fieldCount; i++) {
        const FieldInfo& field = info->fields[i];
        Str fname(fieldName);
        fieldName += len(fname) + 1;
        if (field.type == SettingType::Comment || field.offset == (size_t)-1) {
            continue;
        }
        u8* fieldPtr = base + field.offset;
        TempStr path = len(prefix) > 0 ? fmt("%s.%s", prefix, fname) : str::DupTemp(fname);
        if (field.type == SettingType::Struct) {
            const auto* sub = (const StructInfo*)field.value;
            if (FindSettingInStruct(sub, fieldPtr, path, name, typeOut, ptrOut)) {
                return true;
            }
            continue;
        }
        if (str::EqI(fname, name) || str::EqI(path, name)) {
            *typeOut = field.type;
            *ptrOut = fieldPtr;
            return true;
        }
    }
    return false;
}

// Case-insensitive leaf or dotted path (e.g. "SelectionToolbar", "Fullscreen.ShowMenubar").
bool* FindSettingsBoolSetting(Str name) {
    // These permissions are intentionally granted in Settings, not via a
    // generic boolean toggle command or shortcut.
    if (str::EqI(name, StrL("EnableAI")) || str::EqI(name, StrL("EnableOnlineTranslation")) ||
        str::EqI(name, StrL("OfflineMode")))
        return nullptr;
    if (!gSettings || len(name) == 0) {
        return nullptr;
    }
    SettingType type = SettingType::Comment;
    u8* p = nullptr;
    if (!FindSettingInStruct(&gSettingsInfo, (u8*)gSettings, {}, name, &type, &p) || type != SettingType::Bool) {
        return nullptr;
    }
    return (bool*)p;
}

void ToggleSettingsBool(bool* p) {
    if (!p) {
        return;
    }
    *p = !*p;
    ScheduleSaveSettings();
    ApplySettingsToOpenWindows();
}

// the FieldInfo of a setting by case-insensitive leaf or dotted path
static const FieldInfo* FindSettingField(const StructInfo* info, Str prefix, Str name) {
    const char* fieldName = info->fieldNames;
    for (u16 i = 0; i < info->fieldCount; i++) {
        const FieldInfo& field = info->fields[i];
        Str fname(fieldName);
        fieldName += len(fname) + 1;
        if (field.type == SettingType::Comment || field.offset == (size_t)-1) {
            continue;
        }
        TempStr path = len(prefix) > 0 ? fmt("%s.%s", prefix, fname) : str::DupTemp(fname);
        if (field.type == SettingType::Struct) {
            const FieldInfo* found = FindSettingField((const StructInfo*)field.value, path, name);
            if (found) {
                return found;
            }
            continue;
        }
        if (str::EqI(fname, name) || str::EqI(path, name)) {
            return &field;
        }
    }
    return nullptr;
}

// the allowed values of an enum setting, nullptr for any other setting
const char** GetSettingsEnumValues(Str path) {
    const FieldInfo* field = FindSettingField(&gSettingsInfo, {}, path);
    return field ? field->enumValues : nullptr;
}

// SaveSettings() re-generates these strings from their parsed twins, which would
// clobber the text we just wrote unless the twin is updated as well.
static void UpdateParsedSettingTwin(Str path, Str value) {
    if (str::EqI(path, StrL("DefaultDisplayMode"))) {
        gSettings->defaultDisplayModeEnum = DisplayModeFromString(value, DisplayMode::Automatic);
    } else if (str::EqI(path, StrL("DefaultZoom"))) {
        gSettings->defaultZoomFloat = ZoomFromString(value, kZoomActualSize);
    } else if (str::EqI(path, StrL("ImageUI.DefaultZoom"))) {
        gSettings->imageUI.defaultZoomFloat = ZoomFromString(value, 0);
    } else if (str::EqI(path, StrL("ComicBookUI.DefaultZoom"))) {
        gSettings->comicBookUI.defaultZoomFloat = ZoomFromString(value, 0);
    }
}

// Parses value for the setting's own type, writes it and applies it to the
// running app. Arrays and compact structs aren't handled: they need the
// advanced settings dialog or the settings file.
bool SetSettingsValueFromStr(Str path, Str value) {
    SettingType type = SettingType::Comment;
    u8* p = nullptr;
    if (!gSettings || len(path) == 0) {
        return false;
    }
    if (!FindSettingInStruct(&gSettingsInfo, (u8*)gSettings, {}, path, &type, &p)) {
        return false;
    }
    // snapshot the settings that need an explicit apply (tabs, menu bar, ...)
    // before we overwrite them, so we can act on what actually changed
    SettingsApplyState before = GetSettingsApplyState();
    switch (type) {
        case SettingType::Bool:
            *(bool*)p = str::EqI(value, StrL("true")) || str::Eq(value, StrL("1"));
            break;
        case SettingType::Int:
            *(int*)p = ParseInt(value);
            break;
        case SettingType::Float:
            str::Parse(value, "%f", (float*)p);
            break;
        case SettingType::Color: {
            auto* parsed = (ParsedColor*)p;
            str::ReplaceWithCopy(&parsed->s, value);
            // the cached parse belonged to the old text
            parsed->wasParsed = false;
            parsed->parsedOk = false;
            break;
        }
        case SettingType::String:
            str::ReplaceWithCopy((Str*)p, value);
            break;
        default:
            return false;
    }
    UpdateParsedSettingTwin(path, value);
    ScheduleSaveSettings();
    // reload so everything derived from settings (theme, fonts, parsed colors,
    // custom commands, accelerators ...) is re-computed and applied
    ForceReloadSettings();
    ApplyChangedSettingsAndRelayout(before);
    return true;
}

FileState* NewFileState(Str filePath) {
    FileState* fs = (FileState*)DeserializeStruct(&gFileStateInfo, {});
    SetFileStatePath(fs, filePath);
    return fs;
}

FileEBookUI* NewFileEBookUI() {
    return (FileEBookUI*)DeserializeStruct(&gFileEBookUIInfo, {});
}

FileEBookUI* CopyFileEBookUI(const FileEBookUI* src) {
    if (!src) {
        return nullptr;
    }
    auto* res = NewFileEBookUI();
    str::ReplaceWithCopy(&res->fontName, src->fontName);
    res->fontSize = src->fontSize;
    res->lineSpacing = src->lineSpacing;
    res->layoutDx = src->layoutDx;
    res->layoutDy = src->layoutDy;
    str::ReplaceWithCopy(&res->ignoreDocumentCSS, src->ignoreDocumentCSS);
    str::ReplaceWithCopy(&res->customCSS, src->customCSS);
    return res;
}

void DeleteFileEBookUI(FileEBookUI* v) {
    if (v) {
        FreeStruct(&gFileEBookUIInfo, v);
    }
}

void DeleteFileState(FileState* fs) {
    FreePixmap(fs->thumbnail);
    FreeStruct(&gFileStateInfo, fs);
}

Favorite* NewFavorite(Str pageNo, Str name, Str pageLabel) {
    Favorite* fav = (Favorite*)DeserializeStruct(&gFavoriteInfo, {});
    str::ReplaceWithCopy(&fav->pageNo, pageNo);
    str::ReplaceWithCopy(&fav->name, name);
    str::ReplaceWithCopy(&fav->pageLabel, pageLabel);
    return fav;
}

Favorite* NewFavorite(int pageNo, Str name, Str pageLabel) {
    return NewFavorite(FormatStoredPagePosTemp(pageNo), name, pageLabel);
}

void DeleteFavorite(Favorite* fav) {
    FreeStruct(&gFavoriteInfo, fav);
}

// Namespace is product-specific but common to Classic and NG. A purpose
// includes the exact configured endpoint for credentials sent to a service.
// No protected token may be silently reused with a different endpoint.
constexpr Str kSettingsCredentialScope = StrL("org.reader." kAppName);

static TempStr CredentialPurposeTemp(Str fieldName, Str endpoint) {
    str::TrimWsBoth(endpoint);
    if (str::Eq(fieldName, StrL("OnlineApiKey")) && len(endpoint) == 0) {
        endpoint = StrL("https://web.sumatrapdfreader.org");
    }
    return fmt("%d:%s:%s", len(fieldName), fieldName, endpoint);
}

// Keep only hashes of plaintext and opaque envelopes in this bounded
// process-local cache. Reusing an already verified envelope avoids repeated
// native-store writes during autosave or when a PDF's history is refreshed.
struct CredentialCacheEntry {
    u8 digest[32]{};
    Str sealed;
};
static Mutex gCredentialCacheMu;
static Vec<CredentialCacheEntry> gCredentialCache;

static void CredentialCacheDigest(Str purpose, Str value, u8 digest[32]) {
    str::Builder input;
    input.Append(fmt("%d:%s:", len(purpose), purpose));
    input.Append(value);
    CalcSHA2Digest(ToStr(input), digest);
    WipeSecret(ToStr(input));
}

static Str CredentialCacheFind(Str purpose, Str value) {
    u8 digest[32];
    CredentialCacheDigest(purpose, value, digest);
    defer { WipeSecret(Str((char*)digest, sizeof(digest))); };
    ScopedMutex lock(&gCredentialCacheMu);
    for (const CredentialCacheEntry& entry : gCredentialCache) {
        if (memcmp(entry.digest, digest, sizeof(digest)) == 0) return str::Dup(entry.sealed);
    }
    return {};
}

static void CredentialCacheRememberDigest(const u8 digest[32], Str sealed) {
    CredentialCacheEntry entry;
    memcpy(entry.digest, digest, sizeof(entry.digest));
    defer { WipeSecret(Str((char*)entry.digest, sizeof(entry.digest))); };
    ScopedMutex lock(&gCredentialCacheMu);
    for (CredentialCacheEntry& old : gCredentialCache) {
        if (memcmp(old.digest, entry.digest, sizeof(entry.digest)) == 0) {
            str::ReplaceWithCopy(&old.sealed, sealed);
            return;
        }
    }
    if (len(gCredentialCache) >= 1024) {
        str::Free(gCredentialCache[0].sealed);
        WipeSecret(Str((char*)gCredentialCache[0].digest, sizeof(gCredentialCache[0].digest)));
        VecRemoveAt(gCredentialCache, 0);
    }
    entry.sealed = str::Dup(sealed);
    if (!VecAppend(gCredentialCache, entry)) str::Free(entry.sealed);
}

static void CredentialCacheRemember(Str purpose, Str value, Str sealed) {
    u8 digest[32];
    CredentialCacheDigest(purpose, value, digest);
    CredentialCacheRememberDigest(digest, sealed);
    WipeSecret(Str((char*)digest, sizeof(digest)));
}

static void CredentialCacheInvalidate(Str sealed) {
    ScopedMutex lock(&gCredentialCacheMu);
    for (int i = len(gCredentialCache) - 1; i >= 0; i--) {
        if (str::Eq(gCredentialCache[i].sealed, sealed)) {
            str::Free(gCredentialCache[i].sealed);
            WipeSecret(Str((char*)gCredentialCache[i].digest, sizeof(gCredentialCache[i].digest)));
            VecRemoveAt(gCredentialCache, i);
        }
    }
}

Str ReadSettingsCredential(Str fieldName, Str value, Str endpoint) {
    if (!IsSealedLocalSecret(value)) return str::Dup(value);
    Str result;
    TempStr purpose = CredentialPurposeTemp(fieldName, endpoint);
    if (!OpenLocalSecret(kSettingsCredentialScope, purpose, value, &result)) {
        CredentialCacheInvalidate(value);
        FreeSecret(&result);
        return {};
    }
    CredentialCacheRemember(purpose, result, value);
    return result;
}

#if !OS_WIN && !OS_WASM
struct PdfCredentialReadRequest {
    Str field;
    Str envelope;
    Str result;
    std::mutex mutex;
    std::condition_variable done;
    bool finished = false;
    AtomicInt refs = 2; // waiting caller and worker
    void Release() {
        if (AtomicIntDec(&refs) == 0) delete this;
    }
    ~PdfCredentialReadRequest() {
        str::Free(field);
        FreeSecret(&envelope);
        FreeSecret(&result);
    }
};
static AtomicInt gPdfCredentialReadsActive = 0;

static void PdfCredentialReadWorker(PdfCredentialReadRequest* req) {
    defer {
        AtomicIntDec(&gPdfCredentialReadsActive);
        req->Release();
    };
    Str revealed;
    TempStr purpose = CredentialPurposeTemp(req->field, {});
    if (OpenLocalSecretWithoutPrompt(kSettingsCredentialScope, purpose, req->envelope, &revealed)) {
        CredentialCacheRemember(purpose, revealed, req->envelope);
    } else {
        FreeSecret(&revealed);
    }
    {
        std::lock_guard<std::mutex> lock(req->mutex);
        req->result = revealed;
        req->finished = true;
    }
    req->done.notify_one();
}
#endif

Str ReadPdfSettingsCredential(Str fieldName, Str value, int* remainingMs) {
    if (!IsSealedLocalSecret(value)) return str::Dup(value);
#if OS_WIN
    (void)remainingMs;
    return ReadSettingsCredential(fieldName, value);
#elif OS_WASM
    (void)fieldName;
    (void)remainingMs;
    return {};
#else
    if (!remainingMs || *remainingMs <= 0) return {};
    // Do not allow a broken Secret Service/Keychain to accumulate a worker for
    // every restored tab or tried default password. No native lookup here is
    // allowed to prompt. The UI can offer the regular PDF password instead.
    if (AtomicIntInc(&gPdfCredentialReadsActive) > 4) {
        AtomicIntDec(&gPdfCredentialReadsActive);
        *remainingMs = 0;
        return {};
    }
    auto* req = new PdfCredentialReadRequest();
    defer { req->Release(); };
    req->field = str::Dup(fieldName);
    req->envelope = str::Dup(value);
    auto start = std::chrono::steady_clock::now();
    RunAsync(MkFunc0(PdfCredentialReadWorker, req), StrL("ReadPdfCredential"));
    std::unique_lock<std::mutex> lock(req->mutex);
    bool ready = req->done.wait_for(lock, std::chrono::milliseconds(*remainingMs), [&req] { return req->finished; });
    int elapsed = (int)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();
    *remainingMs = std::max(0, *remainingMs - std::max(1, elapsed));
    if (!ready) {
        *remainingMs = 0;
        return {};
    }
    Str valueOut = req->result;
    req->result = {};
    return valueOut;
#endif
}

bool SealSettingsCredential(Str fieldName, Str value, Str endpoint, Str* sealed, bool reuse) {
    *sealed = {};
    if (len(value) == 0) return true;
    if (IsSealedLocalSecret(value)) {
        // Retain inaccessible or newer-format envelopes instead of losing
        // existing user data. The consumer may not be able to open it.
        *sealed = str::Dup(value);
        return len(*sealed) > 0;
    }
    TempStr purpose = CredentialPurposeTemp(fieldName, endpoint);
    if (reuse) {
        *sealed = CredentialCacheFind(purpose, value);
        if (len(*sealed) > 0) return true;
    }
    if (!SealLocalSecret(kSettingsCredentialScope, purpose, value, sealed)) return false;
    Str verified;
    bool ok = OpenLocalSecret(kSettingsCredentialScope, purpose, *sealed, &verified) && str::Eq(verified, value);
    FreeSecret(&verified);
    if (!ok) {
        RemoveLocalSecret(kSettingsCredentialScope, purpose, *sealed);
        str::FreePtr(sealed);
    } else if (reuse) {
        CredentialCacheRemember(purpose, value, *sealed);
    }
    return ok;
}

bool RemoveSettingsCredential(Str fieldName, Str sealed, Str endpoint) {
    CredentialCacheInvalidate(sealed);
    return RemoveLocalSecret(kSettingsCredentialScope, CredentialPurposeTemp(fieldName, endpoint), sealed);
}

// Do not turn an unlocked PDF into a new plaintext setting. Preserve an
// older saved credential if a replacement cannot be protected.
static void CredentialSessionOnlyWarning() {
    static bool shown = false;
    if (!shown && !gAppQuitting) {
        shown = true;
        MaybeDelayedWarningNotification(Tr("The credential could not be stored securely. It is available for this session only."));
    }
}

#if !OS_WIN && !OS_WASM
struct PendingPdfCredential {
    Str path;
    u8 digest[32]{};
    u32 id = 0;
};
// All changes to this list and to FileState take place on the UI thread.
static Vec<PendingPdfCredential> gPendingPdfCredentials;
static u32 gPdfCredentialReqId = 0;

static int PendingPdfCredentialIndex(Str path) {
    for (int i = 0; i < len(gPendingPdfCredentials); ++i) {
        if (str::EqI(gPendingPdfCredentials[i].path, path)) return i;
    }
    return -1;
}

static void CancelPendingPdfCredential(Str path) {
    int i = PendingPdfCredentialIndex(path);
    if (i < 0) return;
    str::Free(gPendingPdfCredentials[i].path);
    WipeSecret(Str((char*)gPendingPdfCredentials[i].digest, 32));
    VecRemoveAt(gPendingPdfCredentials, i);
}

struct PdfCredentialRequest {
    Str path;
    Str previous;
    Str value;
    Str sealed;
    u32 id = 0;
    ~PdfCredentialRequest() {
        str::Free(path);
        FreeSecret(&previous);
        FreeSecret(&value);
        FreeSecret(&sealed);
    }
};

static void DiscardPdfCredentialRequest(PdfCredentialRequest* req) {
    AutoDelete del(req);
    if (len(req->sealed)) RemoveSettingsCredential(StrL("DecryptionKey"), req->sealed);
}

static void PdfCredentialFinished(PdfCredentialRequest* req) {
    int i = PendingPdfCredentialIndex(req->path);
    bool active = i >= 0 && gPendingPdfCredentials[i].id == req->id;
    FileState* state = active && gSettings && FileHistoryStates() && !gAppQuitting && !gDontSaveSettings &&
                               HasPermission(Perm::SavePreferences)
                           ? FileHistoryFindByPath(req->path)
                           : nullptr;
    if (!state || !str::Eq(state->decryptionKey, req->previous)) {
        if (active) CancelPendingPdfCredential(req->path);
        // A cancelled or superseded worker created a fresh reference, not a
        // shared cached one. Remove that unused item off the UI thread.
        RunAsync(MkFunc0(DiscardPdfCredentialRequest, req), StrL("DiscardPdfCredential"));
        return;
    }
    AutoDelete del(req);
    if (len(req->sealed) == 0) {
        // Keep the attempted digest until the user clears/reopens the profile
        // or the value changes. Autosave must not repeatedly unlock a vault.
        CredentialSessionOnlyWarning();
        return;
    }
    CancelPendingPdfCredential(req->path);
    CredentialCacheRemember(CredentialPurposeTemp(StrL("DecryptionKey"), {}), req->value, req->sealed);
    FreeSecret(&state->decryptionKey);
    state->decryptionKey = req->sealed;
    req->sealed = {};
    ScheduleSaveSettings();
}

static void PdfCredentialWorker(PdfCredentialRequest* req) {
    SealSettingsCredential(StrL("DecryptionKey"), req->value, {}, &req->sealed, false);
    uitask::Post(MkFunc0(PdfCredentialFinished, req), "PdfCredentialFinished");
}
#endif

void CancelPdfCredentialWork(Str path) {
#if !OS_WIN && !OS_WASM
    if (len(path) > 0) {
        CancelPendingPdfCredential(path);
    } else {
        while (len(gPendingPdfCredentials) > 0) {
            CancelPendingPdfCredential(gPendingPdfCredentials[0].path);
        }
    }
#else
    (void)path;
#endif
}

void RecordPdfDecryptionKey(FileState* state, Str value) {
    if (!state) return;
#if OS_WASM
    // The browser-hosted edition has its own existing storage model.
    str::ReplaceWithCopy(&state->decryptionKey, value);
#else
    if (len(value) == 0) {
#if !OS_WIN
        if (FileHistoryStates() && FileHistoryFindByPath(state->filePath) == state) CancelPendingPdfCredential(state->filePath);
#endif
        FreeSecret(&state->decryptionKey);
        return;
    }
    if (!HasPermission(Perm::SavePreferences)) return;
    if (IsSealedLocalSecret(value)) {
        str::ReplaceWithCopy(&state->decryptionKey, value);
        return;
    }
    Str sealed = CredentialCacheFind(CredentialPurposeTemp(StrL("DecryptionKey"), {}), value);
    if (len(sealed) > 0) {
        FreeSecret(&state->decryptionKey);
        state->decryptionKey = sealed;
        return;
    }
#if OS_WIN
    if (!SealSettingsCredential(StrL("DecryptionKey"), value, {}, &sealed)) {
        CredentialSessionOnlyWarning();
        return;
    }
    FreeSecret(&state->decryptionKey);
    state->decryptionKey = sealed;
#else
    // Display snapshots can be temporary FileStates. Do not start a store
    // operation from a snapshot that is not part of the actual file history.
    if (!FileHistoryStates() || FileHistoryFindByPath(state->filePath) != state || gAppQuitting || gDontSaveSettings) return;
    // Existing legacy credentials are migrated through the explicit migration
    // path, not by opening a restored tab and prompting to unlock a vault.
    if (str::Eq(state->decryptionKey, value)) return;
    PendingPdfCredential pending;
    pending.path = str::Dup(state->filePath);
    CredentialCacheDigest(CredentialPurposeTemp(StrL("DecryptionKey"), {}), value, pending.digest);
    int i = PendingPdfCredentialIndex(state->filePath);
    if (i >= 0 && memcmp(gPendingPdfCredentials[i].digest, pending.digest, 32) == 0) {
        str::Free(pending.path);
        WipeSecret(Str((char*)pending.digest, 32));
        return;
    }
    CancelPendingPdfCredential(state->filePath);
    pending.id = ++gPdfCredentialReqId;
    if (!VecAppend(gPendingPdfCredentials, pending)) {
        str::Free(pending.path);
        WipeSecret(Str((char*)pending.digest, 32));
        CredentialSessionOnlyWarning();
        return;
    }
    auto* req = new PdfCredentialRequest();
    req->path = str::Dup(state->filePath);
    req->previous = str::Dup(state->decryptionKey);
    req->value = str::Dup(value);
    req->id = pending.id;
    WipeSecret(Str((char*)pending.digest, 32));
    RunAsync(MkFunc0(PdfCredentialWorker, req), StrL("RememberPdfCredential"));
#endif
#endif
}

// The endpoint context must come from the snapshot being transformed, not
// the currently selected live account. Otherwise a legacy backup could bind
// a credential to the wrong service.

// A single origin must be unambiguous in the raw snapshot. The lenient
// settings reader can accept duplicate blocks/fields but choosing one of
// several different provider addresses for a legacy key would be unsafe.
static bool HasUnambiguousCredentialOrigins(Str data, bool tolerateUnclosed = false) {
    bool unclosed = false;
    SquareTreeNode* root = ParseSquareTree(data, &unclosed);
    defer {
        WipeCredentialContextTree(root);
        delete root;
    };
    if (!root || (unclosed && !tolerateUnclosed)) return false;
    int webOrigins = 0;
    int customBlocks = 0;
    for (const auto* i : root->data) {
        if (str::EqI(i->key, StrL("OnlineServer"))) {
            if (i->child || ++webOrigins > 1) return false;
        } else if (str::EqI(i->key, StrL("CustomAI"))) {
            if (!i->child || ++customBlocks > 1) return false;
            int customOrigins = 0;
            for (const auto* j : i->child->data) {
                if (str::EqI(j->key, StrL("BaseURL")) && (j->child || ++customOrigins > 1)) return false;
            }
        }
    }
    return true;
}

struct CredentialSnapshotContext {
    Str onlineEndpoint;
    Str customEndpoint;
    bool valid = false;
    explicit CredentialSnapshotContext(Str data, bool tolerateUnclosed = false) {
        if (!HasUnambiguousCredentialOrigins(data, tolerateUnclosed)) return;
        Settings* snapshot = NewSettings(data);
        if (!snapshot) return;
        onlineEndpoint = str::Dup(snapshot->onlineServer);
        customEndpoint = str::Dup(snapshot->customAI.baseURL);
        valid = true;
        DeleteSettings(snapshot);
    }
    ~CredentialSnapshotContext() {
        FreeSecret(&onlineEndpoint);
        FreeSecret(&customEndpoint);
    }
    Str Endpoint(Str fieldName) const {
        if (str::Eq(fieldName, StrL("ApiKey"))) return customEndpoint;
        if (str::Eq(fieldName, StrL("OnlineApiKey"))) return onlineEndpoint;
        return {};
    }
};

static bool SealSnapshotValue(void* raw, Str field, Str value, Str* replacement) {
    auto* context = (CredentialSnapshotContext*)raw;
    return SealSettingsCredential(field, value, context->Endpoint(field), replacement);
}

SecretRewriteResult ProtectSettingsSnapshot(Str data, Str* result) {
    *result = {};
    CredentialSnapshotContext context(data);
    if (!context.valid) return SecretRewriteResult::Failed;
    return RewriteSettingsSecrets(&gSettingsInfo, data, SealSnapshotValue, &context, result);
}

// Permit just the previously persisted legacy values during a failed or
// deferred migration, never a new/changed plaintext credential. An old
// digest is consumed once, so duplicate values cannot multiply on disk.
struct LegacyCredentialDigest {
    u8 bytes[32]{};
    bool consumed = false;
};

struct SaveCredentialPolicy {
    CredentialSnapshotContext* current;
    CredentialSnapshotContext* previous;
    Vec<LegacyCredentialDigest> legacy;
    CredentialSaveOutcome* outcome;
    bool retainLegacy;
    bool mayUseVault;
    ~SaveCredentialPolicy() {
        for (auto& entry : legacy) WipeSecret(Str((char*)entry.bytes, sizeof(entry.bytes)));
    }
};

static bool AddLegacyDigest(SaveCredentialPolicy* policy, Str field, Str value) {
    if (len(value) == 0 || IsSealedLocalSecret(value)) return true;
    LegacyCredentialDigest entry;
    CredentialCacheDigest(CredentialPurposeTemp(field, policy->previous->Endpoint(field)), value, entry.bytes);
    bool ok = VecAppend(policy->legacy, entry);
    WipeSecret(Str((char*)entry.bytes, sizeof(entry.bytes)));
    return ok;
}

static bool RememberLegacyValue(void* raw, Str field, Str value, Str* replacement) {
    auto* policy = (SaveCredentialPolicy*)raw;
    if (!AddLegacyDigest(policy, field, value)) return false;
    *replacement = str::Dup(value);
    return len(*replacement) == len(value);
}

// A damaged old primary may still contain valid values read by the tolerant
// settings parser. Preserve those exact legacy values on a failed migration;
// do not create new plaintext backup copies of that damaged file.
static bool CollectLegacyFromDamagedSnapshot(SaveCredentialPolicy* policy, Str previous) {
    for (auto& entry : policy->legacy) WipeSecret(Str((char*)entry.bytes, sizeof(entry.bytes)));
    VecReset(policy->legacy);
    Settings* cfg = NewSettings(previous);
    if (!cfg) return false;
    defer { DeleteSettings(cfg); };
    if (!AddLegacyDigest(policy, StrL("OnlineApiKey"), cfg->onlineApiKey) ||
        !AddLegacyDigest(policy, StrL("ApiKey"), cfg->customAI.apiKey)) return false;
    for (Str value : *cfg->defaultPasswords) {
        if (!AddLegacyDigest(policy, StrL("DefaultPasswords"), value)) return false;
    }
    for (FileState* fs : *cfg->fileStates) {
        if (!AddLegacyDigest(policy, StrL("DecryptionKey"), fs->decryptionKey)) return false;
    }
    return true;
}

static bool ConsumeLegacyValue(SaveCredentialPolicy* policy, Str purpose, Str value) {
    u8 digest[32];
    CredentialCacheDigest(purpose, value, digest);
    defer { WipeSecret(Str((char*)digest, sizeof(digest))); };
    for (auto& entry : policy->legacy) {
        if (!entry.consumed && memcmp(entry.bytes, digest, sizeof(digest)) == 0) {
            entry.consumed = true;
            return true;
        }
    }
    return false;
}

static bool SaveCredentialValue(void* raw, Str field, Str value, Str* replacement) {
    auto* policy = (SaveCredentialPolicy*)raw;
    if (IsSealedLocalSecret(value)) {
        *replacement = str::Dup(value);
        return len(*replacement) == len(value);
    }
    Str endpoint = policy->current->Endpoint(field);
    TempStr purpose = CredentialPurposeTemp(field, endpoint);
    // POSIX never calls a vault from this synchronous disk-write path. The
    // cache contains only previously verified envelopes prepared by workers.
    *replacement = CredentialCacheFind(purpose, value);
    if (len(*replacement) > 0) return true;
    if (policy->mayUseVault && SealSettingsCredential(field, value, endpoint, replacement)) return true;
    if (!policy->retainLegacy) return false;
    if (ConsumeLegacyValue(policy, purpose, value)) {
        policy->outcome->legacyRetained = true;
        *replacement = str::Dup(value);
        return len(*replacement) == len(value);
    }
    // The attempted new value remains in live settings or the open document,
    // not in a newly written plaintext file. Report this to the user.
    policy->outcome->sessionOnly = true;
    *replacement = {};
    return true;
}

static bool PrepareCredentialSaveBytes(Str* bytes, Str previous, bool retainLegacy, bool mayUseVault,
                                       CredentialSaveOutcome& outcome) {
    outcome = {};
    bool damaged = false;
    bool hasPlaintext = HasUnprotectedSettingsSecrets(&gSettingsInfo, *bytes, &damaged);
    if (damaged) return false;
    // This is the ordinary-save path: avoid extra copies, vault calls,
    // settings deserialisation and reserialisation when all credential values
    // are empty or protected. No new ciphertext or native items on autosave.
    if (!hasPlaintext) return true;
    CredentialSnapshotContext current(*bytes);
    if (!current.valid) return false;
    CredentialSnapshotContext old(previous, true);
    if (retainLegacy && len(previous) > 0 && !old.valid) {
        // Do not guess which origin a legacy credential in an ambiguous
        // previous snapshot belonged to. Leave that file intact instead of
        // silently dropping its credential on a failed/deferred migration.
        bool oldDamaged = false;
        if (HasUnprotectedSettingsSecrets(&gSettingsInfo, previous, &oldDamaged) || oldDamaged) return false;
    }
    SaveCredentialPolicy policy{&current, &old, Vec<LegacyCredentialDigest>(), &outcome, retainLegacy, mayUseVault};
    if (retainLegacy && len(previous) > 0 && old.valid) {
        Str unused;
        auto scanned = RewriteSettingsSecrets(&gSettingsInfo, previous, RememberLegacyValue, &policy, &unused);
        FreeSecret(&unused);
        if (scanned == SecretRewriteResult::Failed && !CollectLegacyFromDamagedSnapshot(&policy, previous)) return false;
    }
    Str result;
    auto rewritten = RewriteSettingsSecrets(&gSettingsInfo, *bytes, SaveCredentialValue, &policy, &result);
    if (rewritten == SecretRewriteResult::Failed) return false;
    if (rewritten == SecretRewriteResult::Rewritten) {
        FreeSecret(bytes);
        *bytes = result;
    }
    return true;
}

static bool CredentialSaveBoundaryUnitTest() {
    // No OS vault calls in this deterministic failure-path test. A previously
    // stored legacy key may survive, but a newly entered value cannot be saved.
    constexpr Str old = StrL("OnlineServer = http://127.0.0.1:9332\nOnlineApiKey = synthetic-legacy-for-save\n");
    Str bytes = str::Dup(StrL("OnlineServer = http://127.0.0.1:9332\nOnlineApiKey = synthetic-legacy-for-save\n"
                              "DefaultPasswords = synthetic-new-unprotected\n"
                              "FileStates [\n [\n FilePath = C:/test/synthetic.pdf\n PageNo = 42\n ]\n]\n"));
    defer { FreeSecret(&bytes); };
    CredentialSaveOutcome outcome;
    if (!PrepareCredentialSaveBytes(&bytes, old, true, false, outcome) || !outcome.legacyRetained ||
        !outcome.sessionOnly || str::Contains(bytes, StrL("synthetic-new-unprotected")) ||
        !str::Contains(bytes, StrL("synthetic-legacy-for-save"))) return false;
    Settings* cfg = NewSettings(bytes);
    if (!cfg) return false;
    defer { DeleteSettings(cfg); };
    if (len(*cfg->fileStates) != 1 || !str::Eq((*cfg->fileStates)[0]->pageNo, StrL("42"))) return false;

    // If the old settings were cut off after the credential, preserve that
    // exact existing value when writing the new non-secret session state.
    Str repaired = str::Dup(old);
    defer { FreeSecret(&repaired); };
    constexpr Str truncated = StrL("OnlineServer = http://127.0.0.1:9332\n"
                                    "OnlineApiKey = synthetic-legacy-for-save\nFileStates [\n");
    if (!PrepareCredentialSaveBytes(&repaired, truncated, true, false, outcome) || !outcome.legacyRetained ||
        outcome.sessionOnly || !str::Eq(repaired, old)) return false;

    // A backup cannot introduce a second copy of the deferred legacy secret.
    Str copy = str::Dup(old);
    defer { FreeSecret(&copy); };
    if (PrepareCredentialSaveBytes(&copy, {}, false, false, outcome) || !str::Eq(copy, old)) return false;

    // The same old plaintext does not count as the same credential if its
    // intended recipient has changed. No new cleartext may be written.
    Str moved = str::Dup(StrL("OnlineServer = http://localhost:9332\nOnlineApiKey = synthetic-legacy-for-save\n"));
    defer { FreeSecret(&moved); };
    if (!PrepareCredentialSaveBytes(&moved, old, true, false, outcome) || outcome.legacyRetained ||
        !outcome.sessionOnly || str::Contains(moved, StrL("synthetic-legacy-for-save"))) return false;

    // If an older profile contains conflicting origins, a normal save must
    // not silently discard its still-unprotected credential. A warning at
    // the persistence boundary explains why the original file was retained.
    constexpr Str ambiguous = StrL("OnlineServer = http://127.0.0.1:9332\n"
                                    "OnlineServer = http://localhost:9332\n"
                                    "OnlineApiKey = synthetic-legacy-for-save\n");
    Str ambiguousSave = str::Dup(old);
    defer { FreeSecret(&ambiguousSave); };
    if (PrepareCredentialSaveBytes(&ambiguousSave, ambiguous, true, false, outcome) ||
        !str::Eq(ambiguousSave, old)) return false;

    // Unknown envelopes must not be interpreted as plaintext or destroyed.
    constexpr Str unknown = StrL("OnlineApiKey = @local-secret:v99:future-format\n");
    Str future = str::Dup(unknown);
    defer { FreeSecret(&future); };
    if (!PrepareCredentialSaveBytes(&future, {}, false, false, outcome) || !str::Eq(future, unknown) ||
        outcome.legacyRetained || outcome.sessionOnly) return false;

    if (!OS_WIN && !getenv("STEADFAST_TEST_NATIVE_SECRETS")) return true;
    // Real OS storage is exercised only in the isolated native test environment.
    Str sealed;
    constexpr Str canary = StrL("synthetic-native-save-boundary");
    constexpr Str endpoint = StrL("http://127.0.0.1:9332");
    if (!SealSettingsCredential(StrL("OnlineApiKey"), canary, endpoint, &sealed)) return false;
    defer {
        RemoveSettingsCredential(StrL("OnlineApiKey"), sealed, endpoint);
        FreeSecret(&sealed);
    };
    Str native = str::Dup(fmt("OnlineServer = %s\nOnlineApiKey = %s\n", endpoint, canary));
    defer { FreeSecret(&native); };
    if (!PrepareCredentialSaveBytes(&native, {}, false, false, outcome) || str::Contains(native, canary) ||
        outcome.legacyRetained || outcome.sessionOnly) return false;
    Settings* cfgNative = NewSettings(native);
    if (!cfgNative) return false;
    defer { DeleteSettings(cfgNative); };
    if (!str::Eq(cfgNative->onlineApiKey, sealed)) return false;
    Str revealed = ReadSettingsCredential(StrL("OnlineApiKey"), cfgNative->onlineApiKey, endpoint);
    defer { FreeSecret(&revealed); };
    return str::Eq(revealed, canary);
}

#if !OS_WASM
struct RetiredWebCredential {
    Str value;
    Str endpoint;
};
struct RetiredWebCredentials {
    Vec<RetiredWebCredential> items;
    ~RetiredWebCredentials() {
        for (auto& item : items) {
            FreeSecret(&item.value);
            str::Free(item.endpoint);
        }
    }
    bool Add(Str value, Str endpoint) {
        if (!IsSealedLocalSecret(value)) return true;
        for (const auto& item : items) {
            if (str::Eq(item.value, value) && str::Eq(item.endpoint, endpoint)) return true;
        }
        RetiredWebCredential added{str::Dup(value), str::Dup(endpoint)};
        if (len(added.value) != len(value) || len(added.endpoint) != len(endpoint) || !VecAppend(items, added)) {
            FreeSecret(&added.value);
            str::Free(added.endpoint);
            return false;
        }
        return true;
    }
};

struct ForgetWebSnapshotContext {
    RetiredWebCredentials* retired;
    Str endpoint;
    Str keep;
};

static bool ForgetWebSnapshotValue(void* raw, Str field, Str value, Str* replacement) {
    auto* context = (ForgetWebSnapshotContext*)raw;
    if (!str::Eq(field, StrL("OnlineApiKey"))) {
        *replacement = str::Dup(value);
        return len(*replacement) == len(value);
    }
    *replacement = {};
    return str::Eq(value, context->keep) || context->retired->Add(value, context->endpoint);
}

static SecretRewriteResult ReplaceWebSnapshotValue(Str data, Str replacement, Str requestedOrigin,
                                                   RetiredWebCredentials* retired, Str* output) {
    *output = {};
    CredentialSnapshotContext origin(data);
    if (!origin.valid) return SecretRewriteResult::Failed;
    if (len(replacement) > 0) {
        if (!IsSealedLocalSecret(replacement) ||
            !str::Eq(CredentialPurposeTemp(StrL("OnlineApiKey"), origin.onlineEndpoint),
                     CredentialPurposeTemp(StrL("OnlineApiKey"), requestedOrigin))) return SecretRewriteResult::Failed;
    }
    ForgetWebSnapshotContext context{retired, origin.onlineEndpoint, replacement};
    Str stripped;
    auto result = RewriteSettingsSecrets(&gSettingsInfo, data, ForgetWebSnapshotValue, &context, &stripped);
    if (result == SecretRewriteResult::Failed) return result;
    if (len(replacement) == 0) {
        *output = stripped;
        return result;
    }
    defer { FreeSecret(&stripped); };
    // The secret rewriter doesn't invoke callbacks for empty fields. Replace
    // the root key explicitly in the parsed raw snapshot, without serialising
    // the live Settings instance or changing any tab/session values.
    Str source = len(stripped) ? stripped : data;
    SquareTreeNode* root = ParseSquareTree(source);
    if (!root) return SecretRewriteResult::Failed;
    defer {
        WipeCredentialContextTree(root);
        delete root;
    };
    for (int i = len(root->data) - 1; i >= 0; --i) {
        auto* item = root->data[i];
        if (!str::EqI(item->key, StrL("OnlineApiKey"))) continue;
        if (item->child) WipeCredentialContextTree(item->child);
        else WipeSecret(item->str);
        root->RemoveDataAt(i);
    }
    str::Builder out;
    out.Append(StrL("\xef\xbb\xbf"));
    SerializeSquareTreeNode(out, root, StrL("\t"), StrL("\r\n"), 0);
    out.Append(StrL("OnlineApiKey = "));
    out.Append(replacement);
    out.Append(StrL("\r\n"));
    *output = out.TakeStr();
    return len(*output) > 0 ? SecretRewriteResult::Rewritten : SecretRewriteResult::Failed;
}

// Protect the saved legacy Web credential that the user just used. This is
// not account rotation: a different key or origin in an older backup must
// remain available for the separate, explicit profile-wide migration.
struct PromoteWebSnapshotContext {
    Str legacy;
    Str replacement;
    bool sameOrigin;
    int keyCount = 0;
    bool matched = false;
};

static bool PromoteWebSnapshotCredential(void* raw, Str field, Str value, Str* output) {
    auto* context = (PromoteWebSnapshotContext*)raw;
    if (str::Eq(field, StrL("OnlineApiKey"))) {
        ++context->keyCount;
        if (context->sameOrigin && str::Eq(value, context->legacy)) {
            context->matched = true;
            *output = str::Dup(context->replacement);
            return len(*output) == len(context->replacement);
        }
    }
    *output = str::Dup(value);
    return len(*output) == len(value);
}

static SecretRewriteResult PromoteWebSnapshotValue(Str data, Str legacy, Str replacement, Str requestedOrigin,
                                                 bool requireMatch, Str* output) {
    *output = {};
    CredentialSnapshotContext origin(data);
    if (!origin.valid || len(legacy) == 0 || IsSealedLocalSecret(legacy) || !IsSealedLocalSecret(replacement))
        return SecretRewriteResult::Failed;
    bool sameOrigin = str::Eq(CredentialPurposeTemp(StrL("OnlineApiKey"), origin.onlineEndpoint),
                              CredentialPurposeTemp(StrL("OnlineApiKey"), requestedOrigin));
    if (!sameOrigin) return requireMatch ? SecretRewriteResult::Failed : SecretRewriteResult::Unchanged;
    PromoteWebSnapshotContext context{legacy, replacement, sameOrigin};
    auto result = RewriteSettingsSecrets(&gSettingsInfo, data, PromoteWebSnapshotCredential, &context, output);
    if (requireMatch && (!context.matched || context.keyCount != 1)) {
        FreeSecret(output);
        return SecretRewriteResult::Failed;
    }
    return result;
}

static void ReportWebCredentialCleanupFailure() {
    if (!gAppQuitting) {
        MaybeDelayedWarningNotification(Tr("The key was removed from settings, but could not be removed from the system credential store."));
    }
}

static void RemoveRetiredWebCredentials(RetiredWebCredentials* retired) {
    AutoDelete del(retired);
    bool ok = true;
    for (const auto& item : retired->items) {
        if (!RemoveSettingsCredential(StrL("OnlineApiKey"), item.value, item.endpoint)) ok = false;
    }
    if (!ok) uitask::Post(MkFunc0Void(ReportWebCredentialCleanupFailure), "ReportWebCredentialCleanupFailure");
}
#endif

bool ReplaceOnlineSettingsCredential(Str replacement, Str requestedOrigin, bool* writeAttempted) {
    if (writeAttempted) *writeAttempted = false;
    if (!gSettings || gDontSaveSettings || !HasPermission(Perm::SavePreferences)) return false;
#if OS_WASM
    (void)requestedOrigin;
    FreeSecret(&gSettings->onlineApiKey);
    gSettings->onlineApiKey = str::Dup(replacement);
    ScheduleSaveSettings();
    return true;
#else
    TempStr path = GetSettingsPathTemp();
    if (len(replacement) > 0) {
        if (!IsSealedLocalSecret(replacement)) return false;
        // For a new, empty profile create a normal saved profile first. Do
        // not discard a previous backup until a primary can be written.
        if ((!file::Exists(path) || file::GetSize(path) == 0) && !SaveSettings()) return false;
        if (!file::Exists(path) || file::GetSize(path) <= 0) return false;
    }
    if (!gSettingsProfileLock.locked || !gSettingsProfileLock.TryExclusive()) return false;
    defer {
        if (!gSettingsProfileLock.ReturnToShared()) logf("Settings profile lock could not be restored after replacing Web credentials\n");
    };
    auto* retired = new RetiredWebCredentials();
    AutoDelete cleanup(retired);
    if (!str::Eq(gSettings->onlineApiKey, replacement) &&
        !retired->Add(gSettings->onlineApiKey, gSettings->onlineServer)) return false;
    CredentialMigrationPlan plan;
    auto protect = [retired, path, replacement, requestedOrigin](Str snapshot, Str data, Str* result) {
        return ReplaceWebSnapshotValue(data, str::Eq(snapshot, path) ? replacement : Str{}, requestedOrigin, retired, result);
    };
    if (!plan.PrepareWithPaths(path, protect)) return false;
    WatchedFileSetIgnore(gWatchedSettingsFile, true);
    defer { WatchedFileSetIgnore(gWatchedSettingsFile, false); };
    // Remove old references in both backups first. If one fails, do not
    // claim that forgetting the account succeeded or remove a vault item.
    // A write can end in an uncertain state (e.g. a failed readback after
    // rename). The caller must not delete a new native reference that may
    // have reached disk, even if the operation cannot be verified.
    if (writeAttempted) *writeAttempted = true;
    auto result = plan.Commit(true);
    if (result != CredentialMigrationResult::Unchanged && result != CredentialMigrationResult::Rewritten) return false;
    FreeSecret(&gSettings->onlineApiKey);
    gSettings->onlineApiKey = str::Dup(replacement);
    Str current = file::ReadFile(path);
    defer { FreeSecret(&current); };
    if (len(replacement) > 0) {
        Settings* verify = NewSettings(current);
        if (!verify) return false;
        defer { DeleteSettings(verify); };
        if (!str::Eq(verify->onlineApiKey, replacement)) return false;
    }
    RememberLastSavedPrefs(current);
    gSettings->lastPrefUpdate = file::GetModificationTime(path);
    // Check that no retired envelope remains in any current snapshot. Never
    // delete a native item whose reference is still in a managed file.
    for (const auto& snapshot : plan.snapshots) {
        if (!file::Exists(snapshot.path)) continue;
        Str bytes = file::ReadFile(snapshot.path);
        defer { FreeSecret(&bytes); };
        if (len(bytes) == 0 && file::GetSize(snapshot.path) != 0) return false;
        for (const auto& item : retired->items) {
            if (str::Contains(bytes, item.value)) return false;
        }
    }
    for (const auto& item : retired->items) CredentialCacheInvalidate(item.value);
    // Transfer ownership only after all referenced files have been verified.
    cleanup.o = nullptr;
    if (len(retired->items) == 0) {
        delete retired;
        ScheduleSaveSettings();
        return true;
    }
#if OS_WIN
    RemoveRetiredWebCredentials(retired); // DPAPI has no separate vault entry
#else
    RunAsync(MkFunc0(RemoveRetiredWebCredentials, retired), StrL("ForgetWebCredential"));
#endif
    ScheduleSaveSettings();
    return true;
#endif
}

bool PromoteOnlineSettingsCredential(Str legacy, Str replacement, Str requestedOrigin, bool* writeAttempted) {
    if (writeAttempted) *writeAttempted = false;
#if OS_WASM
    (void)legacy;
    (void)replacement;
    (void)requestedOrigin;
    return false;
#else
    if (!gSettings || gDontSaveSettings || !HasPermission(Perm::SavePreferences) ||
        len(legacy) == 0 || IsSealedLocalSecret(legacy) || !IsSealedLocalSecret(replacement) ||
        !str::Eq(gSettings->onlineApiKey, legacy)) return false;
    TempStr path = GetSettingsPathTemp();
    if (!file::Exists(path) || file::GetSize(path) <= 0 ||
        !gSettingsProfileLock.locked || !gSettingsProfileLock.TryExclusive()) return false;
    defer {
        if (!gSettingsProfileLock.ReturnToShared()) logf("Settings profile lock could not be restored after Web credential protection\n");
    };
    CredentialMigrationPlan plan;
    auto protect = [path, legacy, replacement, requestedOrigin](Str snapshot, Str data, Str* result) {
        return PromoteWebSnapshotValue(data, legacy, replacement, requestedOrigin, str::Eq(snapshot, path), result);
    };
    if (!plan.PrepareWithPaths(path, protect) || len(plan.snapshots[0].replacement) == 0) return false;
    WatchedFileSetIgnore(gWatchedSettingsFile, true);
    defer { WatchedFileSetIgnore(gWatchedSettingsFile, false); };
    // Retain a possibly committed native reference even after uncertain I/O.
    if (writeAttempted) *writeAttempted = true;
    if (plan.Commit(true) != CredentialMigrationResult::Rewritten) return false;
    Str current = file::ReadFile(path);
    defer { FreeSecret(&current); };
    if (!str::Eq(current, plan.snapshots[0].replacement)) return false;
    Settings* cfg = NewSettings(current);
    if (!cfg) return false;
    defer { DeleteSettings(cfg); };
    if (!str::Eq(cfg->onlineApiKey, replacement)) return false;
    CredentialCacheRemember(CredentialPurposeTemp(StrL("OnlineApiKey"), requestedOrigin), legacy, replacement);
    FreeSecret(&gSettings->onlineApiKey);
    gSettings->onlineApiKey = str::Dup(replacement);
    RememberLastSavedPrefs(current);
    gSettings->lastPrefUpdate = file::GetModificationTime(path);
    CrashHandlerSetSettings(gSettings);
    gLegacyMigrationPending = ProfileNeedsCredentialMigration(path);
    if (gLegacyMigrationPending) ShowLegacyCredentialMigrationWarning();
    ScheduleSaveSettings();
    return true;
#endif
}

bool ForgetOnlineSettingsCredential() {
    return ReplaceOnlineSettingsCredential({}, {});
}

static bool CredentialForgetPlanUnitTest(Str path) {
#if OS_WASM
    return true;
#else
    TempStr backup = str::JoinTemp(path, StrL(".bak"));
    TempStr recovery = str::JoinTemp(path, StrL(".bak.recovery"));
    Str paths[] = {path, backup, recovery};
    constexpr Str raw = StrL("synthetic-old-web-key-forget");
    constexpr Str other = StrL("@local-secret:v99:unrelated-ai-envelope");
    constexpr Str opaque = StrL("@local-secret:v99:synthetic-web-envelope");
    for (int i = 0; i < dimofi(paths); ++i) {
        TempStr text = fmt("UiLanguage = en\nOnlineServer = http://127.0.0.1:9332\nOnlineApiKey = %s\n"
                           "CustomAI [\n BaseURL = https://provider.example.invalid/v1\n ApiKey = %s\n]\n"
                           "FileStates [\n [\n FilePath = C:/test/synthetic.pdf\n PageNo = %d\n ]\n]\n",
                           i == 0 ? opaque : raw, other, i + 21);
        if (!file::WriteFileAtomic(paths[i], text)) return false;
    }
    constexpr Str replacement = StrL("@local-secret:v99:synthetic-replacement-envelope");
    // Promoting a saved legacy key is not changing accounts. A matching
    // raw key in the same origin is protected; a prior unrelated key is
    // retained rather than erased or rebound to a different server.
    {
        constexpr Str primary = StrL("OnlineServer = http://127.0.0.1:9332\n"
                                     "OnlineApiKey = synthetic-old-web-key-forget\n");
        constexpr Str foreign = StrL("OnlineServer = http://localhost:9332\n"
                                     "OnlineApiKey = synthetic-old-web-key-forget\n");
        constexpr Str another = StrL("OnlineServer = http://127.0.0.1:9332\n"
                                     "OnlineApiKey = synthetic-other-web-key\n");
        Str promoted;
        defer { FreeSecret(&promoted); };
        if (PromoteWebSnapshotValue(primary, raw, replacement, StrL("http://127.0.0.1:9332"), true, &promoted) !=
                SecretRewriteResult::Rewritten ||
            str::Contains(promoted, raw) || !str::Contains(promoted, replacement)) return false;
        FreeSecret(&promoted);
        if (PromoteWebSnapshotValue(foreign, raw, replacement, StrL("http://127.0.0.1:9332"), false, &promoted) !=
                SecretRewriteResult::Unchanged || len(promoted)) return false;
        if (PromoteWebSnapshotValue(another, raw, replacement, StrL("http://127.0.0.1:9332"), false, &promoted) !=
                SecretRewriteResult::Unchanged || len(promoted)) return false;
        if (PromoteWebSnapshotValue(another, raw, replacement, StrL("http://127.0.0.1:9332"), true, &promoted) !=
                SecretRewriteResult::Failed || len(promoted)) return false;
        Str duplicate = str::Dup(str::JoinTemp(primary, StrL("OnlineApiKey = synthetic-other-web-key\n")));
        defer { FreeSecret(&duplicate); };
        if (PromoteWebSnapshotValue(duplicate, raw, replacement, StrL("http://127.0.0.1:9332"), true, &promoted) !=
                SecretRewriteResult::Failed || len(promoted)) return false;
    }
    {
        RetiredWebCredentials replaced;
        CredentialMigrationPlan plan;
        auto rotate = [&](Str file, Str data, Str* output) {
            return ReplaceWebSnapshotValue(data, str::Eq(file, path) ? replacement : Str{},
                                           StrL("http://127.0.0.1:9332"), &replaced, output);
        };
        if (!plan.PrepareWithPaths(path, rotate) || plan.Commit(true) != CredentialMigrationResult::Rewritten ||
            len(replaced.items) != 1 || !str::Eq(replaced.items[0].value, opaque)) return false;
        for (const Str file : paths) {
            Str snapshot = file::ReadFile(file);
            defer { FreeSecret(&snapshot); };
            if (str::Contains(snapshot, raw) || str::Contains(snapshot, opaque) ||
                str::Contains(snapshot, replacement) != str::Eq(file, path)) return false;
        }
    }
    RetiredWebCredentials retired;
    auto forget = [&retired](Str data, Str* output) {
        CredentialSnapshotContext origin(data);
        if (!origin.valid) return SecretRewriteResult::Failed;
        ForgetWebSnapshotContext context{&retired, origin.onlineEndpoint, {}};
        return RewriteSettingsSecrets(&gSettingsInfo, data, ForgetWebSnapshotValue, &context, output);
    };
    {
        CredentialMigrationPlan plan;
        if (!plan.Prepare(path, forget) || plan.Commit(true) != CredentialMigrationResult::Rewritten ||
            len(retired.items) != 1 || !str::Eq(retired.items[0].value, replacement)) return false;
    }
    auto verify = [&](Str file, int page) {
        Str bytes = file::ReadFile(file);
        defer { FreeSecret(&bytes); };
        if (len(bytes) == 0 || str::Contains(bytes, raw) || str::Contains(bytes, opaque) || str::Contains(bytes, replacement)) return false;
        Settings* cfg = NewSettings(bytes);
        if (!cfg) return false;
        defer { DeleteSettings(cfg); };
        return len(cfg->onlineApiKey) == 0 && str::Eq(cfg->customAI.apiKey, other) &&
               len(*cfg->fileStates) == 1 && str::Eq((*cfg->fileStates)[0]->pageNo, fmt("%d", page));
    };
    for (int i = 0; i < dimofi(paths); ++i) if (!verify(paths[i], i + 21)) return false;
    // Restoring an older reading session must not resurrect the forgotten key
    // or change an unrelated, possibly newer-format native envelope.
    return RestoreSettingsRecoveryFiles(path) == SettingsRecoveryResult::Ok &&
           verify(path, 23) && verify(backup, 21) && !file::Exists(recovery);
#endif
}

bool CanProtectSavedCredentials() {
    return !OS_WASM && gSettings && gLegacyMigrationPending && !gCredentialMigrationInFlight &&
           !gForTesting && !gDontSaveSettings && HasPermission(Perm::SavePreferences);
}

#if !OS_WASM
struct MigrationCredentialEntry {
    Str field;
    Str endpoint;
    Str sealed;
    u8 digest[32]{};
    bool owned = false; // a new, unshared OS item created by this worker
    bool keep = false; // referenced or potentially referenced after a write
};

struct InteractiveCredentialMigration {
    Str path;
    u32 generation = 0;
    CredentialMigrationPlan plan;
    Vec<MigrationCredentialEntry> credentials;
    bool prepared = false;
    ~InteractiveCredentialMigration() {
        str::Free(path);
        for (auto& entry : credentials) {
            str::Free(entry.field);
            str::Free(entry.endpoint);
            FreeSecret(&entry.sealed);
            WipeSecret(Str((char*)entry.digest, sizeof(entry.digest)));
        }
    }
};

struct TrackedMigrationContext {
    InteractiveCredentialMigration* migration;
    CredentialSnapshotContext* origins;
};

static bool SealTrackedMigrationValue(void* raw, Str field, Str value, Str* output) {
    auto* ctx = (TrackedMigrationContext*)raw;
    if (IsSealedLocalSecret(value)) {
        *output = str::Dup(value);
        return len(*output) == len(value);
    }
    Str endpoint = ctx->origins->Endpoint(field);
    TempStr purpose = CredentialPurposeTemp(field, endpoint);
    MigrationCredentialEntry entry;
    CredentialCacheDigest(purpose, value, entry.digest);
    defer { WipeSecret(Str((char*)entry.digest, sizeof(entry.digest))); };
    for (const auto& saved : ctx->migration->credentials) {
        if (memcmp(saved.digest, entry.digest, sizeof(entry.digest)) == 0) {
            *output = str::Dup(saved.sealed);
            return len(*output) == len(saved.sealed);
        }
    }
    entry.sealed = CredentialCacheFind(purpose, value);
    if (len(entry.sealed) == 0) {
        // Do not publish a new reference in the process-wide cache until it
        // is actually committed. Otherwise a simultaneous autosave could
        // keep the item alive even if this migration later fails.
        if (!SealSettingsCredential(field, value, endpoint, &entry.sealed, false)) return false;
        entry.owned = true;
    }
    entry.field = str::Dup(field);
    entry.endpoint = str::Dup(endpoint);
    *output = str::Dup(entry.sealed);
    if (len(entry.field) != len(field) || len(entry.endpoint) != len(endpoint) ||
        len(*output) != len(entry.sealed) || !VecAppend(ctx->migration->credentials, entry)) {
        if (entry.owned) RemoveSettingsCredential(field, entry.sealed, endpoint);
        str::Free(entry.field);
        str::Free(entry.endpoint);
        FreeSecret(&entry.sealed);
        FreeSecret(output);
        return false;
    }
    return true;
}

static void DisposeInteractiveMigration(InteractiveCredentialMigration* migration) {
    AutoDelete del(migration);
    for (auto& entry : migration->credentials) {
        if (entry.owned && !entry.keep) RemoveSettingsCredential(entry.field, entry.sealed, entry.endpoint);
    }
}

static void RetainCommittedMigrationReferences(InteractiveCredentialMigration* migration) {
    // Called with the exclusive profile lock after an attempted commit. A
    // failed read or unverified write is not proof that a reference is absent.
    for (const auto& snapshot : migration->plan.snapshots) {
        if (!file::Exists(snapshot.path)) continue;
        Str bytes = file::ReadFile(snapshot.path);
        defer { FreeSecret(&bytes); };
        if (len(bytes) == 0 && file::GetSize(snapshot.path) != 0) {
            for (auto& entry : migration->credentials) entry.keep = true;
            continue;
        }
        for (auto& entry : migration->credentials) {
            if (str::Contains(bytes, entry.sealed)) {
                entry.keep = true;
                CredentialCacheRememberDigest(entry.digest, entry.sealed);
            }
        }
    }
}

static void AdoptMigratedValue(Str* live, Str before, Str after) {
    // Never replace a live value the user edited while a worker was active.
    if (len(before) == 0 || !IsSealedLocalSecret(after) || !str::Eq(*live, before)) return;
    Str copy = str::Dup(after);
    if (len(copy) != len(after)) return;
    FreeSecret(live);
    *live = copy;
}

static void AdoptMigratedPrimaryCredentials(Str before, Str after) {
    if (!gSettings || len(before) == 0 || len(after) == 0) return;
    Settings* old = NewSettings(before);
    Settings* now = NewSettings(after);
    defer {
        DeleteSettings(old);
        DeleteSettings(now);
    };
    if (!old || !now) return;
    // Match origins as well as saved values, and update only the credential
    // fields. Do not reload or regenerate any tab, favourite or reading state.
    if (str::Eq(CredentialPurposeTemp(StrL("OnlineApiKey"), old->onlineServer),
                CredentialPurposeTemp(StrL("OnlineApiKey"), gSettings->onlineServer))) {
        AdoptMigratedValue(&gSettings->onlineApiKey, old->onlineApiKey, now->onlineApiKey);
    }
    if (str::Eq(CredentialPurposeTemp(StrL("ApiKey"), old->customAI.baseURL),
                CredentialPurposeTemp(StrL("ApiKey"), gSettings->customAI.baseURL))) {
        AdoptMigratedValue(&gSettings->customAI.apiKey, old->customAI.apiKey, now->customAI.apiKey);
    }
    auto& livePasswords = *gSettings->defaultPasswords;
    if (len(livePasswords) == len(*old->defaultPasswords) && len(livePasswords) == len(*now->defaultPasswords)) {
        for (int i = 0; i < len(livePasswords); ++i) {
            AdoptMigratedValue(&livePasswords[i], (*old->defaultPasswords)[i], (*now->defaultPasswords)[i]);
        }
    }
    if (FileHistoryStates()) {
        for (FileState* prev : *old->fileStates) {
            FileState* live = FileHistoryFindByPath(prev->filePath);
            if (!live || !str::Eq(live->decryptionKey, prev->decryptionKey)) continue;
            for (FileState* migrated : *now->fileStates) {
                if (!str::Eq(migrated->filePath, prev->filePath)) continue;
                AdoptMigratedValue(&live->decryptionKey, prev->decryptionKey, migrated->decryptionKey);
                break;
            }
        }
    }
}

static void InteractiveCredentialMigrationDone(InteractiveCredentialMigration* migration) {
    defer { RunAsync(MkFunc0(DisposeInteractiveMigration, migration), StrL("DiscardUnusedMigrationCredentials")); };
    gCredentialMigrationInFlight = false;
    if (!gSettings || gAppQuitting || gDontSaveSettings || migration->generation != gCredentialProfileGeneration ||
        !HasPermission(Perm::SavePreferences)) return;
    if (!migration->prepared || !gSettingsProfileLock.locked || !gSettingsProfileLock.TryExclusive()) {
        gLegacyMigrationPending = true;
        ShowLegacyCredentialMigrationWarning();
        return;
    }
    defer {
        if (!gSettingsProfileLock.ReturnToShared()) {
            logf("Settings profile lock could not be restored after credential migration\n");
        }
    };
    WatchedFileSetIgnore(gWatchedSettingsFile, true);
    defer { WatchedFileSetIgnore(gWatchedSettingsFile, false); };
    auto result = migration->plan.Commit();
    RetainCommittedMigrationReferences(migration);
    // Even a partial migration may already have protected the primary. Adopt
    // only a verified exact replacement, so a later save cannot bring old
    // plaintext back because the native-reference cache was evicted.
    auto& primary = migration->plan.snapshots[0];
    if (len(primary.replacement) > 0) {
        Str current = file::ReadFile(migration->path);
        defer { FreeSecret(&current); };
        if (str::Eq(current, primary.replacement)) {
            AdoptMigratedPrimaryCredentials(primary.original, primary.replacement);
            RememberLastSavedPrefs(current);
            gSettings->lastPrefUpdate = file::GetModificationTime(migration->path);
            CrashHandlerSetSettings(gSettings);
        }
    }
    gLegacyMigrationPending = result != CredentialMigrationResult::Rewritten && result != CredentialMigrationResult::Unchanged;
    if (!gLegacyMigrationPending) gLegacyMigrationPending = ProfileNeedsCredentialMigration(migration->path);
    if (gLegacyMigrationPending) ShowLegacyCredentialMigrationWarning();
    else ShowAppTemporaryNotification(Tr("Saved credentials have been protected."));
}

static void InteractiveCredentialMigrationWorker(InteractiveCredentialMigration* migration) {
    // This worker may ask the OS to unlock its store, but it never touches
    // live Settings or writes profile files. Only the UI callback can commit.
    auto protect = [migration](Str data, Str* output) {
        *output = {};
        CredentialSnapshotContext origins(data);
        if (!origins.valid) return SecretRewriteResult::Failed;
        TrackedMigrationContext context{migration, &origins};
        return RewriteSettingsSecrets(&gSettingsInfo, data, SealTrackedMigrationValue, &context, output);
    };
    migration->prepared = migration->plan.Prepare(migration->path, protect);
    uitask::Post(MkFunc0(InteractiveCredentialMigrationDone, migration), "CredentialMigrationDone");
}
#endif

void StartProtectSavedCredentials() {
#if !OS_WASM
    if (!CanProtectSavedCredentials()) return;
    gCredentialMigrationInFlight = true;
    auto* migration = new InteractiveCredentialMigration();
    migration->path = str::Dup(GetSettingsPathTemp());
    migration->generation = gCredentialProfileGeneration;
    RunAsync(MkFunc0(InteractiveCredentialMigrationWorker, migration), StrL("ProtectSavedCredentials"));
#endif
}

Settings* NewSettings(Str data) {
    return (Settings*)DeserializeStruct(&gSettingsInfo, data);
}

// With file history turned off the only thing worth keeping about a file is a
// favorite the user added on purpose. Everything else in a FileState is history
// by definition, and some entries have no user content at all: searching
// creates one just to hang the session-only "jump back here" favorite on
// (SetSearchStartFavorite), which left a bare FilePath in the settings file of
// someone who asked us not to remember opened files (issue #5899).
static bool FileStateWorthKeepingWithoutHistory(FileState* fs) {
    if (!fs) {
        return false;
    }
    // per-document ebook settings are configuration the user typed, not history
    if (fs->eBookUI) {
        return true;
    }
    if (!fs->favorites) {
        return false;
    }
    for (Favorite* fav : *fs->favorites) {
        if (!fav->isTemporary) {
            return true;
        }
    }
    return false;
}

// FileState identity kept when RememberStatePerDocument is false. Display
// fields (page, zoom, scroll, window) are omitted (#5907).
static SeqStrings kFileStateKeepNoPerDoc =
    "Favorites\0EBookUI\0FilePath\0DecryptionKey\0OpenCount\0LastClosedTime\0IsPinned\0IsMissing\0UseDefaultState\0";

// prevData is used to preserve fields that exists in prevField but not in Settings
// caller has to free()
Str SerializeSettings(Settings* prefs, Str prevData, SerializeOpt opt, bool* hasUnclosedBlock) {
    // The two settings mean different things and must not be conflated (#5907):
    // RememberStatePerDocument = false only drops the per-document state (page,
    // zoom, scroll, window placement) - the list of files stays, because that is
    // what the home page shows. RememberOpenedFiles = false drops the list
    // itself, keeping only files the user hung a favorite on (#5899).
    bool dropPerDocState = !prefs->rememberStatePerDocument || !prefs->rememberOpenedFiles;
    bool dropHistory = !prefs->rememberOpenedFiles;

    if (!dropPerDocState) {
        return SerializeStruct(&gSettingsInfo, prefs, prevData, opt, hasUnclosedBlock);
    }

    Vec<FileState> states;
    for (FileState* fs : *prefs->fileStates) {
        if (dropHistory && !FileStateWorthKeepingWithoutHistory(fs)) {
            continue;
        }
        if (!VecAppend(states, *fs)) {
            return {};
        }
        VecLast(states).useDefaultState = true;
    }

    Vec<FileState*> statePtrs;
    if (len(states) > 0 && !VecReserve(statePtrs, len(states))) {
        return {};
    }
    for (FileState& fs : states) {
        VecAppend(statePtrs, &fs);
    }
    Settings snapshot = *prefs;
    snapshot.fileStates = &statePtrs;

    FieldInfo keepFields[dimof(gFileStateFields)];
    str::Builder keepNames;
    int nKeep = 0;
    const char* srcName = gFileStateInfo.fieldNames;
    for (int i = 0; i < dimofi(gFileStateFields); i++) {
        Str name(srcName);
        if (SeqStrIndex(kFileStateKeepNoPerDoc, name) >= 0) {
            keepFields[nKeep++] = gFileStateFields[i];
            keepNames.Append(Str(srcName, len(name) + 1));
        }
        srcName += len(name) + 1;
    }
    StructInfo fileInfo = gFileStateInfo;
    fileInfo.fields = keepFields;
    fileInfo.fieldNames = ToStr(keepNames).s;
    fileInfo.fieldCount = (u16)nKeep;

    Vec<FieldInfo> settingsFields;
    if (!VecAppendN(settingsFields, gSettingsInfo.fields, gSettingsInfo.fieldCount)) {
        return {};
    }
    for (FieldInfo& field : settingsFields) {
        if (field.type == SettingType::Array && field.offset == offsetof(Settings, fileStates)) {
            field.value = (intptr_t)&fileInfo;
            StructInfo settingsInfo = gSettingsInfo;
            settingsInfo.fields = VecData(settingsFields);
            return SerializeStruct(&settingsInfo, &snapshot, prevData, opt, hasUnclosedBlock);
        }
    }
    ReportIf(true);
    return {};
}

Str SerializeCrashReportSettings(const Settings* settings) {
    // Keep diagnostic preferences, rather than personal reading history,
    // free-form text, custom commands or integration destinations. This copy
    // must not change the live settings or their on-disk representation.
    Vec<FileState*> files;
    Vec<SessionData*> sessions;
    Vec<TabGroup*> groups;
    Vec<Str> strings;
    Vec<SelectionHandler*> handlers;
    Vec<TextSnippet*> snippets;
    Vec<Stamp*> stamps;
    Vec<ExternalViewer*> viewers;
    Vec<Shortcut*> shortcuts;
    Settings captured = *settings;
    captured.fileStates = &files;
    captured.sessionData = &sessions;
    captured.tabGroups = &groups;
    captured.reopenOnce = &strings;
    captured.selectionHandlers = &handlers;
    captured.textSnippets = &snippets;
    captured.stamps = &stamps;
    captured.externalViewers = &viewers;
    captured.shortcuts = &shortcuts;
    captured.ofdTrustedCertificates = &strings;
    captured.ddeNotifyServer = {};
    captured.ddeNotifyTopic = {};
    captured.inverseSearchCmdLine = {};
    captured.thumbnailCacheDir = {};
    captured.downloadDirectory = {};
    captured.temporaryFileDestDir = {};
    captured.onlineServer = {};
    captured.customAI.baseURL = {};
    captured.customAI.apiKeyEnv = {};
    captured.annotations.defaultAuthor = {};
    captured.annotations.signatureImage = {};
    return SerializeSettings(&captured, {}, SerializeOpt::NoSecrets);
}

void DeleteSettings(Settings* gp) {
    if (!gp) {
        return;
    }

    for (FileState* ds : *gp->fileStates) {
        FreePixmap(ds->thumbnail);
    }
    FreeStruct(&gSettingsInfo, gp);
}

SessionData* NewSessionData() {
    return (SessionData*)DeserializeStruct(&gSessionDataInfo, {});
}

TabState* NewTabState(FileState* fs) {
    TabState* state = (TabState*)DeserializeStruct(&gTabStateInfo, {});
    str::ReplaceWithCopy(&state->filePath, fs->filePath);
    str::ReplaceWithCopy(&state->displayMode, fs->displayMode);
    str::ReplaceWithCopy(&state->pageNo, fs->pageNo);
    str::ReplaceWithCopy(&state->zoom, fs->zoom);
    state->rotation = fs->rotation;
    state->scrollPos = fs->scrollPos;
    state->showToc = fs->showToc;
    str::ReplaceWithCopy(&state->sidebarView, fs->sidebarView);
    *state->tocState = *fs->tocState;
    return state;
}

void DeleteTabState(TabState* state) {
    FreeStruct(&gTabStateInfo, state);
}

void FreeSessionData(SessionData* data) {
    FreeStruct(&gSessionDataInfo, data);
}

void FreeSessionDataVec(Vec<SessionData*>* sessionData) {
    ReportIf(!sessionData);
    if (!sessionData) {
        return;
    }
    for (SessionData* data : *sessionData) {
        FreeSessionData(data);
    }
    VecReset(*sessionData);
}

void SetFileStatePath(FileState* fs, Str path) {
    if (fs->filePath && str::EqI(fs->filePath, path)) {
        return;
    }
    str::ReplaceWithCopy(&fs->filePath, path);
}

void SetFileStatePath(FileState* fs, WStr path) {
    SetFileStatePath(fs, ToUtf8Temp(path));
}

Themes* ParseThemes(Str data) {
    return (Themes*)DeserializeStruct(&gThemesInfo, data);
}

void FreeParsedThemes(Themes* themes) {
    if (!themes) {
        return;
    }
    FreeStruct(&gThemesInfo, themes);
}

// The *UI.WindowBgCol setting for the canvas around this engine's pages: PDF,
// DjVu and XPS share FixedPageUI's, reflowed ebooks have EBookUI's (#6543)
ParsedColor& CanvasBgColSetting(EngineBase* engine) {
    if (engine->kind == kindEngineComicBooks) {
        return gSettings->comicBookUI.windowBgCol;
    }
    if (engine->isImageCollection) {
        return gSettings->imageUI.windowBgCol;
    }
    if (engine->isReflowable) {
        return gSettings->eBookUI.windowBgCol;
    }
    return gSettings->fixedPageUI.windowBgCol;
}

static void FreeManageStampsItem(ManageStampsItem& it) {
    str::Free(it.text);
    str::Free(it.color);
    str::Free(it.key);
    it = {};
}

ManageStampsModel::~ManageStampsModel() {
    for (ManageStampsItem& it : items) {
        FreeManageStampsItem(it);
    }
}

void ManageStampsInit(ManageStampsModel* m) {
    for (ManageStampsItem& it : m->items) {
        FreeManageStampsItem(it);
    }
    VecClear(m->items);
    for (Stamp* st : *gSettings->stamps) {
        if (!st || str::IsEmptyOrWhiteSpace(st->text)) {
            continue;
        }
        ManageStampsItem it;
        it.text = str::Dup(st->text);
        it.color = str::Dup(st->color.s);
        it.key = str::Dup(st->key);
        VecAppend(m->items, it);
    }
    m->sel = len(m->items) > 0 ? 0 : -1;
}

// a new stamp after the selected one (or at the end), selected
bool ManageStampsAdd(ManageStampsModel* m, Str text, Str color) {
    if (str::IsEmptyOrWhiteSpace(text)) {
        return false;
    }
    ManageStampsItem it;
    it.text = str::Dup(text);
    it.color = str::Dup(color);
    int idx = (m->sel >= 0 && m->sel < len(m->items)) ? m->sel + 1 : len(m->items);
    VecInsertAt(m->items, idx, it);
    m->sel = idx;
    return true;
}

bool ManageStampsUpdate(ManageStampsModel* m, Str text, Str color) {
    if (m->sel < 0 || m->sel >= len(m->items) || str::IsEmptyOrWhiteSpace(text)) {
        return false;
    }
    ManageStampsItem& it = m->items[m->sel];
    str::ReplaceWithCopy(&it.text, text);
    str::ReplaceWithCopy(&it.color, color);
    return true;
}

void ManageStampsRemove(ManageStampsModel* m) {
    if (m->sel < 0 || m->sel >= len(m->items)) {
        return;
    }
    FreeManageStampsItem(m->items[m->sel]);
    VecRemoveAt(m->items, m->sel);
    if (m->sel >= len(m->items)) {
        m->sel = len(m->items) - 1;
    }
}

bool ManageStampsCanMove(ManageStampsModel* m, int dir) {
    int to = m->sel + dir;
    return m->sel >= 0 && m->sel < len(m->items) && to >= 0 && to < len(m->items);
}

void ManageStampsMove(ManageStampsModel* m, int dir) {
    if (!ManageStampsCanMove(m, dir)) {
        return;
    }
    int to = m->sel + dir;
    std::swap(m->items[m->sel], m->items[to]);
    m->sel = to;
}

static void FreeStamp(Stamp* st) {
    str::Free(st->text);
    str::Free(st->color.s);
    str::Free(st->key);
    free(st);
}

// writes the stamps to the settings, which re-creates their commands
void ManageStampsApply(ManageStampsModel* m) {
    for (Stamp* st : *gSettings->stamps) {
        if (st) {
            FreeStamp(st);
        }
    }
    VecClear(*gSettings->stamps);
    for (ManageStampsItem& it : m->items) {
        Stamp* st = AllocStruct<Stamp>();
        str::ReplaceWithCopy(&st->text, it.text);
        if (!str::IsEmptyOrWhiteSpace(it.color)) {
            SetColorText(st->color, it.color);
        }
        if (len(it.key) > 0) {
            str::ReplaceWithCopy(&st->key, it.key);
        }
        VecAppend(*gSettings->stamps, st);
    }
    logf("ManageStampsApply: %d stamps\n", len(m->items));
    ScheduleSaveSettings();
    ForceReloadSettings();
}

// for -dbg-control TestManageStamps: one stamp per line, '*' marks the selected one
TempStr ManageStampsStateTemp(ManageStampsModel* m) {
    str::Builder out;
    for (int i = 0; i < len(m->items); i++) {
        ManageStampsItem& it = m->items[i];
        out.Append(fmt("%s%s|%s\n", i == m->sel ? StrL("*") : StrL(""), it.text, it.color));
    }
    return ToStrTemp(out);
}
