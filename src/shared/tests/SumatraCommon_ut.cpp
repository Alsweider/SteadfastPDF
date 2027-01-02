/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

#include "base/Base.h"
#include "base/Crypto.h"
#include "base/CmdLineArgs.h"
#include "base/File.h"
#include "base/GuessFileType.h"
#include "base/Http.h"
#include "base/SettingsUtil.h"
#include "base/Timer.h"

#include "gui/UIModels.h"

#include "Settings.h"
#include "DocController.h"
#include "DocProperties.h"
#include "EngineBase.h"
#include "EngineAll.h"
#include "AppSettings.h"
#include "DisplayMode.h"
#include "Flags.h"
#include "Commands.h"
#include "RestrictedUseConfig.h"
#include "MainWindow.h"
#include "SumatraControlCommon.h"
#include "PdfSync.h"
#include "UpdateCheck.h"
#include "UpdateCheckCommon.h"
#include "HomePageCommon.h"
#include "FileThumbnails.h"
#include "HexViewCommon.h"
#include "SumatraPDFWebCommon.h"
#include "base/HtmlTags.h"
#include "GumboHtmlParser.h"
#include "gui/PlatformFont.h"
#include "gui/PlatformText.h"
#include "HtmlFormatter.h"
#include "SumatraConfig.h"
#if OS_WIN
#include "base/ScopedWin.h"
#include "SumatraDialogs.h"
#include "Print.h"
#include "UpgradeThumbnailPolicy.h"
#endif
#include "SumatraLog.h"
#include "BridgeAnimation.h"

struct OpenDdeArgs {
    bool parsed = false;
    TempStr filePath;
    int newWindow = 0;
    int setFocus = 0;
    int forceRefresh = 0;
    int inCurrentTab = 0;
    Str next;
};
OpenDdeArgs ParseOpenDdeCmd(Str cmd);
int ApplyOpenNewWindow(int newWindow, int inCurrentTab);
int FindDebounceDelayMs(int nChars);
TempStr ForwardSearchFailTextTemp(int ret, Str fileName, int line, int page);

// must be last to over-write assert()
#include "base/tests/UtAssert.h"

// App-level unit tests that run in both orig and ng. Each app's Sumatra_ut.cpp
// calls them from its driver.

// The policy and random selection are independent of the UI, so linked
// component tests on every platform exercise them with deterministic fixtures.
static void HomeTipPrivacyTest() {
    StrVec catalogue;
    catalogue.Append(StrL("AI (Help/AI-Chat-with-document)"));
    catalogue.Append(StrL("Translation (Help/Customize-search-translation-services#search-or-translate-the-selection)"));
    catalogue.Append(StrL("Ordinary reading tip"));
    constexpr int ai = 0, translation = 1, ordinary = 2;
    utassert(!HomeTipAllowed(catalogue[ai], false, false));
    utassert(!HomeTipAllowed(catalogue[ai], false, true));
    utassert(HomeTipAllowed(catalogue[ai], true, false));
    utassert(HomeTipAllowed(catalogue[ai], true, true));
    utassert(!HomeTipAllowed(catalogue[translation], false, false));
    utassert(!HomeTipAllowed(catalogue[translation], true, false));
    utassert(HomeTipAllowed(catalogue[translation], false, true));
    utassert(HomeTipAllowed(catalogue[translation], true, true));
    for (bool aiAllowed : {false, true}) {
        for (bool translationAllowed : {false, true}) {
            utassert(HomeTipAllowed(catalogue[ordinary], aiAllowed, translationAllowed));
        }
    }

    // Single eligible alternatives make these checks deterministic, including
    // opt-out while an optional tip was selected and a catalogue with no tips.
    StrVec lines;
    utassert(ChooseHomeTipIndex(lines, false, false, -1) == -1);
    lines.Append(catalogue[ai]);
    lines.Append(catalogue[translation]);
    utassert(ChooseHomeTipIndex(lines, false, false, 0) == -1);
    utassert(ChooseHomeTipIndex(lines, true, false, 1) == 0);
    utassert(ChooseHomeTipIndex(lines, false, true, 0) == 1);
    utassert(ChooseHomeTipIndex(lines, true, false, 0) == 0);
    utassert(ChooseHomeTipIndex(lines, true, true, 0) == 1);
    lines.Append(catalogue[ordinary]);
    utassert(ChooseHomeTipIndex(lines, false, false, 0) == 2);
    utassert(ChooseHomeTipIndex(lines, false, false, 1) == 2);
    utassert(ChooseHomeTipIndex(lines, true, false, 2) == 0);
    utassert(ChooseHomeTipIndex(lines, false, true, 2) == 1);
}

void SteadfastPrivacyAndUpgradePolicyTest() {
    HomeTipPrivacyTest();
    Settings* previous = gSettings;
    if (!gSettings) gSettings = NewSettings({});
    Vec<SettingField> palette, dialog;
    CollectSettingFields(palette);
    CollectSettingFields(dialog, true);
    for (Str name : {StrL("OfflineMode"), StrL("EnableAI"), StrL("EnableOnlineTranslation")}) {
        bool inPalette = false, inDialog = false;
        for (const SettingField& sf : palette) inPalette |= str::Eq(sf.path, name);
        for (const SettingField& sf : dialog) inDialog |= str::Eq(sf.path, name);
        utassert(!inPalette && inDialog == !OS_WASM);
        utassert(FindSettingsBoolSetting(name) == nullptr);
    }
    if (!previous) { DeleteSettings(gSettings); gSettings = nullptr; }
#if OS_WIN
    utassert(IsThumbnailCacheCommandLine(L"dllhost.exe /Processid:{AB8902B4-09CA-4BB6-B78D-A8F59079A8D5}"));
    utassert(IsThumbnailCacheCommandLine(L"\"C:\\Windows\\System32\\dllhost.exe\" /PROCESSID:{ab8902b4-09ca-4bb6-b78d-a8f59079a8d5}"));
    utassert(!IsThumbnailCacheCommandLine(nullptr));
    utassert(!IsThumbnailCacheCommandLine(L"dllhost.exe"));
    utassert(!IsThumbnailCacheCommandLine(L"dllhost.exe /Processid:{00000000-0000-0000-0000-000000000000}"));
    utassert(!IsThumbnailCacheCommandLine(L"dllhost.exe /Processid:{AB8902B4-09CA-4BB6-B78D-A8F59079A8D5} /unexpected"));
    utassert(!IsThumbnailCacheCommandLine(L"dllhost.exe /Processid:{AB8902B4-09CA-4BB6-B78D-A8F59079A8D5}x"));
    RM_UNIQUE_PROCESS a{123, {1, 2}}, b = a;
    utassert(SameUpgradeProcess(a, b));
    b.ProcessStartTime.dwLowDateTime++;
    utassert(!SameUpgradeProcess(a, b));
    b = a; b.dwProcessId++;
    utassert(!SameUpgradeProcess(a, b));
    a = {}; b = {};
    utassert(!SameUpgradeProcess(a, b));
#endif
}

// The gate opens only once the bridge is finished. A delayed tick may
// jump directly to the last frame, which must survive later repaints.
void BridgeAnimationTest() {
    utassert(BridgeAnimation::FitWidth(1000, 400) == 900);
    utassert(BridgeAnimation::FitWidth(905, 800) == 900);
    BridgeAnimation player;
    for (bool full : {false, true}) {
        utassert(player.Update(324, full));
        utassert(player.Running());
        utassert(player.width == 324 && player.height == 144);
        int pier = 111 + 115 * player.width;
        int gate = 262 + 56 * player.width;
        unsigned before = player.pixels[pier];
        utassert(player.DrawFrame(player.FrameAt(full ? 5000 : 3000)));
        utassert(player.pixels[pier] != before);
        unsigned closed = player.pixels[gate];
        auto next = player.FrameAt(full ? 33000 : 4200);
        utassert(player.DrawFrame(next));
        utassert(player.pixels[gate] != closed);
        if (full) {
            utassert(player.Running() && player.background);
            utassert(player.FrameAt(7000) == 168 && player.FrameAt(7100) == 170);
            player.SetPaused(true);
            utassert(player.paused && !player.Due());
            player.SetPaused(false);
        } else {
            utassert(player.FrameAt(4199) == 62 && player.FrameAt(4300) == 63);
            utassert(!player.Running() && !player.Due() && !player.background);
        }
        utassert(!player.Update(324, full));
        BridgeAnimation skipped;
        utassert(skipped.Update(324, full));
        skipped.scene.journey = player.scene.journey;
        auto cycle = full ? player.FrameAt(1000 * Burg::period) : 0;
        utassert(skipped.DrawFrame(next + cycle));
        auto bytes = player.width * player.height * sizeof(unsigned);
        utassert(memcmp(player.pixels, skipped.pixels, bytes) == 0);
        utassert(player.Update(1080, full));
        utassert(player.frame == next && player.Running() == full);
        utassert(player.width == (full ? 1080 : 900));
        utassert(player.Update(324, full));
        utassert(memcmp(player.pixels, skipped.pixels, bytes) == 0);
        if (full) {
            utassert(player.DrawFrame(cycle - 1));
            utassert(player.DrawFrame(cycle));
            utassert(player.DrawFrame(cycle + next));
            utassert(memcmp(player.pixels, skipped.pixels, bytes) == 0);
        }
        player.Reset();
        utassert(!player.pixels && !player.Running());
    }
}

void RestrictedUseConfigTest() {
    RestrictedUseConfig cfg;
    LoadRestrictedUseConfig(cfg, {}, RestrictedUseFile::Missing);
    for (int i = 0; i < RestrictedUseFeatureCount(); i++) {
        utassert(cfg.items[i].enabled);
        utassert(!cfg.items[i].changed);
    }

    Str data = StrL("[Policies]\nInternetAccess = 1\nPrinterAccess = 1\nLinkProtocols = https\n");
    LoadRestrictedUseConfig(cfg, data, RestrictedUseFile::Exists);
    utassert(cfg.items[0].enabled);
    utassert(!cfg.items[1].enabled);
    utassert(cfg.items[4].enabled);
    utassert(str::Eq(cfg.linkProtocols, StrL("https")));

    cfg.items[1].enabled = true;
    UpdateRestrictedUseChanged(cfg);
    utassert(cfg.items[1].changed);
    utassert(RestrictedUseConfigChanged(cfg));

    TempStr saved = SerializeRestrictedUseConfigTemp(cfg);
    RestrictedUseConfig roundTrip;
    LoadRestrictedUseConfig(roundTrip, saved, RestrictedUseFile::Exists);
    for (int i = 0; i < RestrictedUseFeatureCount(); i++) {
        utassert(roundTrip.items[i].enabled == cfg.items[i].enabled);
    }
    utassert(str::Eq(roundTrip.linkProtocols, StrL("https")));
    int crashIdx = RestrictedUseFeatureCount() - 1;
    utassert(str::Eq(RestrictedUseFeatureName(crashIdx), StrL("CrashReports")));
    utassert(!roundTrip.items[crashIdx].enabled);
    LoadRestrictedUseConfig(cfg, StrL("[Policies]\nInternetAccess = 1\nCrashReports = 1\n"), RestrictedUseFile::Exists);
    utassert(cfg.items[0].enabled && cfg.items[crashIdx].enabled);
}

// A deterministic fixture codec tests the settings transformation without
// touching any OS keyring. It is not a storage backend and is never used by
// the application.
struct SecretRewriteFixture {
    int calls = 0;
    int failAt = 0;
};
static bool RewriteFixtureSecret(void* context, Str field, Str value, Str* replacement) {
    auto* fixture = (SecretRewriteFixture*)context;
    fixture->calls++;
    if (fixture->failAt == fixture->calls) return false;
    if (str::StartsWith(value, StrL("@fixture-only:"))) {
        *replacement = str::Dup(value);
        return true;
    }
    *replacement = str::Dup(fmt("@fixture-only:%s:%s", field, str::MemToHexTemp(value)));
    return len(*replacement) > 0;
}

static void SettingsSecretRewriteTest() {
    constexpr Str raw = StrL("OnlineApiKey = old-web-key\nDefaultPasswords = \"two words\" old-password\n"
                             "CustomAI [\n ApiKey = old-ai-key\n Model = local-test\n]\n"
                             "CustomAI [\n ApiKey = duplicate-key\n]\n"
                             "FileStates [\n [\n FilePath = C:/test/session.pdf\n PageNo = 17\n"
                             " DecryptionKey = test-pdf-key\n ]\n]\n"
                             "SessionData [\n [\n TabStates [\n [\n FilePath = C:/test/session.pdf\n"
                             " PageNo = 17\n ]\n ]\n ]\n]\n"
                             "FutureSetting = preserve-this\n");
    SecretRewriteFixture fixture;
    Str transformed;
    bool damagedSnapshot = false;
    utassert(HasUnprotectedSettingsSecrets(&gSettingsInfo, raw, &damagedSnapshot) && !damagedSnapshot);
    utassert(!HasUnprotectedSettingsSecrets(&gSettingsInfo, StrL("OnlineApiKey = @local-secret:v99:future\n"
                                                               "DefaultPasswords = \nUiLanguage = en\n"), &damagedSnapshot) &&
             !damagedSnapshot);
    utassert(HasUnprotectedSettingsSecrets(&gSettingsInfo, StrL("OnlineApiKey = old-key\nSessionData [\n"), &damagedSnapshot) &&
             damagedSnapshot);
    auto result = RewriteSettingsSecrets(&gSettingsInfo, raw, RewriteFixtureSecret, &fixture, &transformed);
    defer { FreeSecret(&transformed); };
    utassert(result == SecretRewriteResult::Rewritten && fixture.calls == 6);
    utassert(!str::Contains(transformed, StrL("old-web-key")));
    utassert(!str::Contains(transformed, StrL("old-ai-key")));
    utassert(!str::Contains(transformed, StrL("duplicate-key")));
    utassert(!str::Contains(transformed, StrL("old-password")));
    utassert(!str::Contains(transformed, StrL("two words")));
    utassert(!str::Contains(transformed, StrL("test-pdf-key")));
    utassert(str::Contains(transformed, StrL("FutureSetting = preserve-this")));
    // Only the independently reviewed credential values change, not the
    // parsed history, session window, document path or reading position.
    Settings* before = NewSettings(raw);
    Settings* after = NewSettings(transformed);
    defer { DeleteSettings(before); DeleteSettings(after); };
    utassert(len(*before->fileStates) == 1 && len(*after->fileStates) == 1);
    utassert(str::Eq((*before->fileStates)[0]->filePath, (*after->fileStates)[0]->filePath));
    utassert(str::Eq((*before->fileStates)[0]->pageNo, (*after->fileStates)[0]->pageNo));
    utassert(len(*before->sessionData) == len(*after->sessionData));
    utassert(len(*after->defaultPasswords) == 2);
    utassert(str::Eq(after->customAI.model, before->customAI.model));
    Str unchanged;
    utassert(RewriteSettingsSecrets(&gSettingsInfo, transformed, RewriteFixtureSecret, &fixture, &unchanged) ==
             SecretRewriteResult::Unchanged);
    utassert(len(unchanged) == 0);
    SecretRewriteFixture failing{0, 3};
    Str failed;
    utassert(RewriteSettingsSecrets(&gSettingsInfo, raw, RewriteFixtureSecret, &failing, &failed) ==
             SecretRewriteResult::Failed);
    utassert(len(failed) == 0);
    SecretRewriteFixture damaged;
    utassert(RewriteSettingsSecrets(&gSettingsInfo, StrL("OnlineApiKey = old-key\nSessionData [\n"),
                                    RewriteFixtureSecret, &damaged, &failed) == SecretRewriteResult::Failed);
    utassert(damaged.calls == 0 && len(failed) == 0);
}

static void NativeCredentialSnapshotTest() {
    // Reject ambiguous endpoint configurations before asking any OS vault
    // to store credentials, including on machines with no native keychain.
    Str rejected;
    utassert(ProtectSettingsSnapshot(StrL("OnlineServer = https://one.invalid\n"
                                         "OnlineServer = https://two.invalid\n"
                                         "OnlineApiKey = synthetic-ambiguous-web\n"), &rejected) ==
             SecretRewriteResult::Failed);
    utassert(len(rejected) == 0);
    utassert(ProtectSettingsSnapshot(StrL("CustomAI [\n BaseURL = https://one.invalid\n ApiKey = synthetic-a\n]\n"
                                         "CustomAI [\n BaseURL = https://two.invalid\n ApiKey = synthetic-b\n]\n"), &rejected) ==
             SecretRewriteResult::Failed);
    utassert(len(rejected) == 0);
    utassert(ProtectSettingsSnapshot(StrL("CustomAI [\n BaseURL = https://one.invalid\n"
                                         " BaseURL = https://two.invalid\n ApiKey = synthetic-c\n]\n"), &rejected) ==
             SecretRewriteResult::Failed);
    utassert(len(rejected) == 0);
    // Only the hosted CI keyring explicitly isolated for this test is used on
    // POSIX. Windows DPAPI has no separate store entry. All values are synthetic.
    if (!OS_WIN && !getenv("STEADFAST_TEST_NATIVE_SECRETS")) return;
    if (OS_WASM) return;
    constexpr Str raw = StrL("OnlineServer = http://127.0.0.1:9332\n"
                             "OnlineApiKey = synthetic-web-key\n"
                             "CustomAI [\n BaseURL = https://provider.example.invalid/v1\n ApiKey = synthetic-ai-key\n]\n"
                             "DefaultPasswords = \"synthetic default password\"\n"
                             "FileStates [\n [\n FilePath = C:/test/synthetic.pdf\n PageNo = 17\n"
                             " DecryptionKey = synthetic-pdf-key\n ]\n]\n");
    Str protectedBytes;
    auto outcome = ProtectSettingsSnapshot(raw, &protectedBytes);
    defer { FreeSecret(&protectedBytes); };
    utassert(outcome == SecretRewriteResult::Rewritten);
    if (outcome != SecretRewriteResult::Rewritten) return;
    utassert(!str::Contains(protectedBytes, StrL("synthetic-web-key")));
    utassert(!str::Contains(protectedBytes, StrL("synthetic-ai-key")));
    utassert(!str::Contains(protectedBytes, StrL("synthetic default password")));
    utassert(!str::Contains(protectedBytes, StrL("synthetic-pdf-key")));
    Settings* cfg = NewSettings(protectedBytes);
    defer { DeleteSettings(cfg); };
    utassert(len(*cfg->defaultPasswords) == 1 && len(*cfg->fileStates) == 1);
    struct Check { Str field; Str value; Str endpoint; Str clear; };
    Check checks[] = {
        {StrL("OnlineApiKey"), cfg->onlineApiKey, cfg->onlineServer, StrL("synthetic-web-key")},
        {StrL("ApiKey"), cfg->customAI.apiKey, cfg->customAI.baseURL, StrL("synthetic-ai-key")},
        {StrL("DefaultPasswords"), (*cfg->defaultPasswords)[0], {}, StrL("synthetic default password")},
        {StrL("DecryptionKey"), (*cfg->fileStates)[0]->decryptionKey, {}, StrL("synthetic-pdf-key")},
    };
    defer {
        for (const Check& c : checks) RemoveSettingsCredential(c.field, c.value, c.endpoint);
    };
    for (const Check& c : checks) {
        utassert(IsSealedLocalSecret(c.value));
        Str opened = ReadSettingsCredential(c.field, c.value, c.endpoint);
        utassert(str::Eq(opened, c.clear));
        FreeSecret(&opened);
        Str denied = ReadSettingsCredential(c.field, c.value, StrL("https://different-provider.invalid"));
        utassert(len(denied) == 0);
        FreeSecret(&denied);
    }
    utassert(str::Eq((*cfg->fileStates)[0]->pageNo, StrL("17")));
    Str unchanged;
    utassert(ProtectSettingsSnapshot(protectedBytes, &unchanged) == SecretRewriteResult::Unchanged);
    utassert(len(unchanged) == 0);
}

void CrashReportSettingsTest() {
    SettingsSecretRewriteTest();
    NativeCredentialSnapshotTest();
    Settings* settings =
        NewSettings(StrL("OnlineApiKey = test-web-key\nDefaultPasswords = test-password\n"
                         "CustomAI [\n  ApiKey = test-custom-ai-key\n  ApiKeyEnv = TEST_CUSTOM_AI_KEY\n]\n"
                         "SessionData [\n  [\n    TabStates [\n      [\n"
                         "        FilePath = C:/test/session.pdf\n      ]\n    ]\n  ]\n]\n"));
    Str all = SerializeSettings(settings, {}, SerializeOpt::All);
    constexpr Str unknown = StrL("FutureSecret = synthetic-unknown-credential\nCustomAI [\n ApiKey = synthetic-duplicate-key\n]\nCustomAI [\n ApiKey = synthetic-other-key\n]\n");
    Str report = SerializeSettings(settings, unknown, SerializeOpt::NoSecrets);
    utassert(!str::Contains(report, StrL("synthetic-unknown-credential")));
    utassert(!str::Contains(report, StrL("synthetic-duplicate-key")));
    utassert(!str::Contains(report, StrL("synthetic-other-key")));
    utassert(str::Contains(all, StrL("test-web-key")));
    utassert(str::Contains(all, StrL("test-password")));
    utassert(str::Contains(all, StrL("test-custom-ai-key")));
    utassert(!str::Contains(report, StrL("test-web-key")));
    utassert(!str::Contains(report, StrL("test-password")));
    utassert(!str::Contains(report, StrL("test-custom-ai-key")));
    utassert(str::Contains(report, StrL("TEST_CUSTOM_AI_KEY")));
    utassert(str::Contains(report, StrL("session.pdf")));

    Settings* privateSettings = NewSettings(StrL(
        "UiLanguage = de\nOfflineMode = true\nCheckForUpdates = false\n"
        "OnlineApiKey = private-web-key\nOnlineServer = https://private-web.invalid/token\n"
        "CustomAI [\n BaseURL = https://private-ai.invalid/token\n ApiKey = private-ai-key\n"
        " ApiKeyEnv = PRIVATE_AI_KEY\n]\n"
        "FileStates [\n [\n FilePath = C:/private/history.pdf\n ]\n]\n"
        "SessionData [\n [\n TabStates [\n [\n FilePath = C:/private/session.pdf\n ]\n ]\n ]\n]\n"
        "TabGroups [\n [\n Name = private-group\n TabFiles [\n [\n Path = C:/private/group.pdf\n ]\n ]\n ]\n]\n"
        "ReopenOnce = C:/private/reopen.pdf\n"
        "SelectionHandlers [\n [\n URL = https://private-selection.invalid/token\n ]\n]\n"
        "TextSnippets [\n [\n Text = private-snippet\n ]\n]\n"
        "ExternalViewers [\n [\n CommandLine = private-external-command\n ]\n]\n"
        "Shortcuts [\n [\n Cmd = private-custom-command\n ]\n]\n"
        "Annotations [\n DefaultAuthor = private-author\n SignatureImage = C:/private/signature.png\n]\n"
        "InverseSearchCmdLine = private-inverse-command\nDownloadDirectory = C:/private/download\n"));
    Str before = SerializeSettings(privateSettings, {}, SerializeOpt::All);
    Str diagnostic = SerializeCrashReportSettings(privateSettings);
    Str after = SerializeSettings(privateSettings, {}, SerializeOpt::All);
    utassert(str::Eq(before, after));
    for (Str sensitive : {StrL("private-web-key"), StrL("private-ai-key"), StrL("PRIVATE_AI_KEY"),
                          StrL("private-web.invalid"), StrL("private-ai.invalid"), StrL("C:/private/history.pdf"),
                          StrL("C:/private/session.pdf"), StrL("private-group"), StrL("C:/private/group.pdf"),
                          StrL("C:/private/reopen.pdf"), StrL("private-selection.invalid"), StrL("private-snippet"),
                          StrL("private-external-command"), StrL("private-custom-command"),
                          StrL("private-inverse-command"), StrL("C:/private/download"), StrL("private-author"),
                          StrL("C:/private/signature.png")}) {
        // Prove the fixture was actually parsed, not merely absent from both serializations.
        utassert(str::Contains(before, sensitive));
        utassert(!str::Contains(diagnostic, sensitive));
    }
    Settings* reduced = NewSettings(diagnostic);
    utassert(reduced->offlineMode && !reduced->checkForUpdates && str::Eq(reduced->uiLanguage, StrL("de")));
    DeleteSettings(reduced);
    DeleteSettings(privateSettings);
    str::Free(before);
    str::Free(diagnostic);
    str::Free(after);
    utassert(!settings->disableCrashReports);
    utassert(settings->checkForUpdates);
    auto* disabled = NewSettings(StrL("DisableCrashReports = true\nCheckForUpdates = false\n"));
    utassert(disabled->disableCrashReports && !disabled->checkForUpdates);
    DeleteSettings(disabled);
    str::Free(all);
    str::Free(report);
    DeleteSettings(settings);
}

void BenchRangeTest() {
    utassert(IsBenchPagesInfo(StrL("1")));
    utassert(IsBenchPagesInfo(StrL("2-4")));
    utassert(IsBenchPagesInfo(StrL("5,7")));
    utassert(IsBenchPagesInfo(StrL("6,8,")));
    utassert(IsBenchPagesInfo(StrL("1-3,4,6-9,13")));
    utassert(IsBenchPagesInfo(StrL("2-")));
    utassert(IsBenchPagesInfo(StrL("loadonly")));

    utassert(!IsBenchPagesInfo(StrL("")));
    utassert(!IsBenchPagesInfo(StrL("-2")));
    utassert(!IsBenchPagesInfo(StrL("2--4")));
    utassert(!IsBenchPagesInfo(StrL("4-2")));
    utassert(!IsBenchPagesInfo(StrL("1-3,loadonly")));
    utassert(!IsBenchPagesInfo({}));
}

void OpenDdeCmdTest() {
    OpenDdeArgs plain = ParseOpenDdeCmd(StrL("[Open(\"docs/file.pdf\")]"));
    utassert(plain.parsed);
    utassert(str::Eq(plain.filePath, StrL("docs/file.pdf")));
    utassert(plain.newWindow == 0 && plain.setFocus == 0 && plain.forceRefresh == 0 && plain.inCurrentTab == 0);

    OpenDdeArgs three = ParseOpenDdeCmd(StrL("[Open(\"docs/file.pdf\",1,0,1)]"));
    utassert(three.parsed);
    utassert(str::Eq(three.filePath, StrL("docs/file.pdf")));
    utassert(three.newWindow == 1 && three.setFocus == 0 && three.forceRefresh == 1 && three.inCurrentTab == 0);

    OpenDdeArgs four = ParseOpenDdeCmd(StrL("[Open(\"docs/file.pdf\",1,1,0,1)]"));
    utassert(four.parsed);
    utassert(four.newWindow == 1 && four.setFocus == 1 && four.forceRefresh == 0 && four.inCurrentTab == 1);
    utassert(ApplyOpenNewWindow(four.newWindow, four.inCurrentTab) == 0);
    utassert(ApplyOpenNewWindow(0, 1) == 1);

    utassert(!ParseOpenDdeCmd(StrL("[Search(\"x\",\"y\")]")).parsed);

    utassert(FindDebounceDelayMs(0) == 1000);
    utassert(FindDebounceDelayMs(2) == 1000);
    utassert(FindDebounceDelayMs(3) == 500);

    TempStr page = ForwardSearchFailTextTemp(PDFSYNCERR_INVALID_PAGE_NUMBER, StrL("a.tex"), 12, 7);
    utassert(str::Eq(page, StrL("Page 7 does not exist")));
    TempStr around = ForwardSearchFailTextTemp(PDFSYNCERR_NORECORD_FOR_THATLINE, StrL("a.tex"), 12, 7);
    utassert(str::Eq(around, StrL("No result found around line 12 in file a.tex")));
    TempStr point = ForwardSearchFailTextTemp(PDFSYNCERR_NOSYNCPOINT_FOR_LINERECORD, StrL("a.tex"), 12, 7);
    utassert(str::Eq(point, around));
    utassert(len(ForwardSearchFailTextTemp(PDFSYNCERR_SYNCFILE_NOTFOUND, StrL("a.tex"), 12, 7)) == 0);
    utassert(len(ForwardSearchFailTextTemp(PDFSYNCERR_SUCCESS, StrL("a.tex"), 12, 7)) == 0);
}

void UpdateCheckDecisionTest() {
    Str sha256Hex;
    utassert(ParseSha256Digest(StrL("sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"),
                               &sha256Hex));
    utassert(str::Eq(sha256Hex, StrL("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef")));
    utassert(ParseSha256Digest(StrL("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"),
                               &sha256Hex));
    utassert(!ParseSha256Digest(StrL("sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdeg"),
                                &sha256Hex));
    utassert(!ParseSha256Digest(StrL("sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcde"),
                                &sha256Hex));
    // GitHub release tags must use the same canonical version format as the build scripts.
    UpdateInfo* release = ParseGitHubReleaseInfo(StrL(
        R"([{"tag_name":"v0.1.0-alpha.3","html_url":"https://github.com/Alsweider/SteadfastPDF/releases/tag/v0.1.0-alpha.3","draft":false,"prerelease":true,"assets":[]}])"));
    utassert(release != nullptr);
    utassert(str::Eq(release->latestVer, StrL("v0.1.0-alpha.3")));
    utassert(str::Eq(release->versionKey, StrL("0.1.0.0.3")));
    delete release;
    release = ParseGitHubReleaseInfo(StrL(
        R"([{"tag_name":"v0.1.0","html_url":"https://github.com/Alsweider/SteadfastPDF/releases/tag/v0.1.0","draft":false,"prerelease":false,"assets":[]},{"tag_name":"v0.1.0-alpha.3","html_url":"https://github.com/Alsweider/SteadfastPDF/releases/tag/v0.1.0-alpha.3","draft":false,"prerelease":true,"assets":[]}])"));
    utassert(release != nullptr);
    utassert(str::Eq(release->latestVer, StrL("v0.1.0")));
    utassert(str::Eq(release->versionKey, StrL("0.1.0.1.0")));
    delete release;
    utassert(ParseGitHubReleaseInfo(StrL(
        R"([{"tag_name":"v01.1.0","html_url":"https://github.com/Alsweider/SteadfastPDF/releases/tag/v01.1.0","draft":false,"prerelease":false,"assets":[]}])")) == nullptr);
    utassert(ParseGitHubReleaseInfo(StrL(
        R"([{"tag_name":"v65536.1.0","html_url":"https://github.com/Alsweider/SteadfastPDF/releases/tag/v65536.1.0","draft":false,"prerelease":false,"assets":[]}])")) == nullptr);
    utassert(ParseGitHubReleaseInfo(StrL(
        R"([{"tag_name":"v0.1.0-alpha.3","html_url":"https://github.com/Alsweider/SteadfastPDF/releases/tag/v0.1.0-alpha.3","draft":false,"prerelease":false,"assets":[]}])")) == nullptr);

    // Stable builds must not be offered a newer alpha when a stable release is available.
    Str mixedChannelReleases = StrL(
        R"([{"tag_name":"v0.2.0-alpha.1","html_url":"https://github.com/Alsweider/SteadfastPDF/releases/tag/v0.2.0-alpha.1","draft":false,"prerelease":true,"assets":[]},{"tag_name":"v0.1.0","html_url":"https://github.com/Alsweider/SteadfastPDF/releases/tag/v0.1.0","draft":false,"prerelease":false,"assets":[]}])");
    release = ParseGitHubReleaseInfo(mixedChannelReleases);
    utassert(release != nullptr);
    utassert(str::Eq(release->latestVer, StrL("v0.2.0-alpha.1")));
    delete release;
    release = ParseGitHubReleaseInfo(mixedChannelReleases, {}, false);
    utassert(release != nullptr);
    utassert(str::Eq(release->latestVer, StrL("v0.1.0")));
    delete release;

    Str validAssetRelease = StrL(
        R"([{"tag_name":"v0.1.0","html_url":"https://github.com/Alsweider/SteadfastPDF/releases/tag/v0.1.0","draft":false,"prerelease":false,"assets":[{"name":"SteadfastPDF-NG-macOS-x64.zip","browser_download_url":"https://github.com/Alsweider/SteadfastPDF/releases/download/v0.1.0/SteadfastPDF-NG-macOS-x64.zip","digest":"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"}]}])");
    release = ParseGitHubReleaseInfo(validAssetRelease, StrL("SteadfastPDF-NG-macOS-x64.zip"));
    utassert(release != nullptr);
    utassert(str::Eq(release->dlURL, StrL("https://github.com/Alsweider/SteadfastPDF/releases/download/v0.1.0/SteadfastPDF-NG-macOS-x64.zip")));
    utassert(str::Eq(release->dlSha256, StrL("sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef")));
    delete release;
    Str invalidAssetRelease = StrL(
        R"([{"tag_name":"v0.1.0","html_url":"https://github.com/Alsweider/SteadfastPDF/releases/tag/v0.1.0","draft":false,"prerelease":false,"assets":[{"name":"SteadfastPDF-NG-macOS-x64.zip","browser_download_url":"https://github.com/Alsweider/SteadfastPDF/releases/download/v0.1.0/SteadfastPDF-NG-macOS-x64.zip","digest":"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdefg"}]}])");
    release = ParseGitHubReleaseInfo(invalidAssetRelease, StrL("SteadfastPDF-NG-macOS-x64.zip"));
    utassert(release != nullptr);
    utassert(len(release->dlURL) == 0);
    delete release;

    UpdateCheckFacts busy;
    busy.inProgress = true;
    busy.userInitiated = true;
    busy.hasInternet = true;
    utassert(DecideUpdateCheck(busy) == UpdateCheckChoice::Skip);

    UpdateCheckFacts offline;
    offline.userInitiated = true;
    utassert(DecideUpdateCheck(offline) == UpdateCheckChoice::Skip);

    UpdateCheckFacts asked;
    asked.userInitiated = true;
    asked.hasInternet = true;
    asked.firstStart = true;
    utassert(DecideUpdateCheck(asked) == UpdateCheckChoice::Check);
    asked.firstStart = false;
    asked.checkForUpdates = false;
    asked.canSavePrefs = true;
    asked.secsSinceLast = 60;
    utassert(DecideUpdateCheck(asked) == UpdateCheckChoice::Check);

    UpdateCheckFacts noPrefs;
    noPrefs.hasInternet = true;
    noPrefs.checkForUpdates = true;
    utassert(DecideUpdateCheck(noPrefs) == UpdateCheckChoice::Skip);

    UpdateCheckFacts optedOut;
    optedOut.hasInternet = true;
    optedOut.canSavePrefs = true;
    utassert(DecideUpdateCheck(optedOut) == UpdateCheckChoice::Skip);

    UpdateCheckFacts first;
    first.hasInternet = true;
    first.canSavePrefs = true;
    first.checkForUpdates = true;
    first.firstStart = true;
    utassert(DecideUpdateCheck(first) == UpdateCheckChoice::Skip);

    UpdateCheckFacts pre;
    pre.hasInternet = true;
    pre.canSavePrefs = true;
    pre.checkForUpdates = true;
    pre.isPreRelease = true;
    utassert(DecideUpdateCheck(pre) == UpdateCheckChoice::Check);

    constexpr int kSecondsInDay = 60 * 60 * 24;
    UpdateCheckFacts daily;
    daily.hasInternet = true;
    daily.canSavePrefs = true;
    daily.checkForUpdates = true;
    daily.secsSinceLast = kSecondsInDay;
    utassert(DecideUpdateCheck(daily) == UpdateCheckChoice::Skip);
    daily.secsSinceLast = kSecondsInDay + 1;
    utassert(DecideUpdateCheck(daily) == UpdateCheckChoice::Check);

    UpdateCheckFacts forced = daily;
    forced.forcePreReleaseOnly = true;
    utassert(DecideUpdateCheck(forced) == UpdateCheckChoice::Skip);
    forced.userInitiated = true;
    utassert(DecideUpdateCheck(forced) == UpdateCheckChoice::Check);

    utassert(!ShouldOfferProgramUpdate(StrL("3.8"), StrL("3.7"), true));
    utassert(ShouldOfferProgramUpdate(StrL("3.8"), StrL("3.7"), false));
    utassert(!ShouldOfferProgramUpdate(StrL("3.7"), StrL("3.7"), false));
    utassert(!ShouldOfferProgramUpdate(StrL("3.6"), StrL("3.7"), false));
    // ng: yy.mm.dd[.n]
    utassert(ShouldOfferProgramUpdate(StrL("26.11.20.1"), StrL("26.11.20"), false));
    utassert(ShouldOfferProgramUpdate(StrL("26.12.01"), StrL("26.11.20.3"), false));

    // a server-supplied url shown in a task dialog must not add a link
    TempStr shown = NoLinkMarkupTemp(StrL("x <a href=\"https://evil\">y</a>"));
    utassert(str::Eq(shown, StrL("x _a href=\"https://evil\"_y_/a_")));
    utassert(str::Eq(NoLinkMarkupTemp(StrL("https://a/b")), StrL("https://a/b")));
    utassert(!ShouldOfferProgramUpdate(StrL("26.11.20"), StrL("26.11.20.1"), false));
    utassert(IsValidProgramVersion(StrL("26.11.20.1")));

    Str allowed[] = {StrL("https://www.sumatrapdfreader.org/")};
    Str url = StrL("https://www.sumatrapdfreader.org/update-check-rel.txt");
    utassert(ClassifyUpdateInfoFetch(url, 0, 200, 4, allowed, 1) == UpdateInfoFetch::Ok);
    Str evil = StrL("https://evil.example/update-check-rel.txt");
    utassert(ClassifyUpdateInfoFetch(evil, 0, 200, 4, allowed, 1) == UpdateInfoFetch::UnlistedUrl);
    utassert(ClassifyUpdateInfoFetch(url, 5, 200, 4, allowed, 1) == UpdateInfoFetch::TransportError);
    utassert(ClassifyUpdateInfoFetch(url, 0, 404, 4, allowed, 1) == UpdateInfoFetch::BadStatus);
    utassert(ClassifyUpdateInfoFetch(url, 0, 200, 0, allowed, 1) == UpdateInfoFetch::EmptyBody);

    utassert(str::Eq(InstallerUpgradeArgsTemp(true, true, StrL("C:/SumatraPDF.exe")), StrL(" -fast-install")));
    utassert(str::Eq(InstallerUpgradeArgsTemp(true, false, StrL("C:/SumatraPDF.exe")), StrL(" -install")));
    TempStr portable = InstallerUpgradeArgsTemp(false, true, StrL("C:/SumatraPDF.exe"));
    utassert(str::Eq(portable, StrL(" -sleep-ms 2000 -exit-when-done -update-self-to \"C:/SumatraPDF.exe\"")));
    utassert(str::Eq(portable, InstallerUpgradeArgsTemp(false, false, StrL("C:/SumatraPDF.exe"))));

    // ng on Linux: package.txt and the update info's Package-<key> lines
    TempStr key;
    utassert(ParseLinuxPackageInfo(StrL("Kind: deb\nKey: ubuntu24.04-x86_64\n"), &key) == LinuxPkgKind::Deb);
    utassert(str::Eq(key, StrL("ubuntu24.04-x86_64")));
    utassert(ParseLinuxPackageInfo(StrL("Key: appimage-x86_64\r\nKind: appimage\r\n"), &key) == LinuxPkgKind::AppImage);
    utassert(str::Eq(key, StrL("appimage-x86_64")));
    utassert(ParseLinuxPackageInfo(StrL("Kind: snap\nKey: x\n"), &key) == LinuxPkgKind::None);
    utassert(ParseLinuxPackageInfo(StrL("Kind: deb\n"), &key) == LinuxPkgKind::None);
    // the key goes into a lookup and a log: nothing but [a-z0-9._-]
    utassert(ParseLinuxPackageInfo(StrL("Kind: deb\nKey: ../x y\n"), &key) == LinuxPkgKind::None);
    utassert(LinuxPkgInstallsItself(LinuxPkgKind::Rpm) && !LinuxPkgInstallsItself(LinuxPkgKind::Tar));

    Str info = StrL(
        "[SumatraPDF]\nLatest: 26.12.08\n"
        "Package-ubuntu24.04-x86_64: https://www.sumatrapdfreader.org/dlng/linux/26.12.08/a.deb\n"
        "Package-ubuntu24.04-x86_64-Sha256: abcd\n"
        "Package-tar-x86_64: https://www.sumatrapdfreader.org/dlng/linux/26.12.08/a.tar.xz\n");
    TempStr pkgUrl;
    TempStr pkgSha;
    utassert(FindLinuxPackage(info, StrL("ubuntu24.04-x86_64"), &pkgUrl, &pkgSha));
    utassert(str::Eq(pkgUrl, StrL("https://www.sumatrapdfreader.org/dlng/linux/26.12.08/a.deb")));
    utassert(str::Eq(pkgSha, StrL("abcd")));
    utassert(FindLinuxPackage(info, StrL("tar-x86_64"), &pkgUrl, &pkgSha) && len(pkgSha) == 0);
    utassert(!FindLinuxPackage(info, StrL("fedora45-x86_64"), &pkgUrl, &pkgSha));
}

void ControlFrameActionTest() {
    utassert(ControlFrameActionFor((u16)ControlCmd::WaitRenderIdle) == ControlFrameAction::WaitRenderIdle);
    utassert(ControlFrameActionFor((u16)ControlCmd::WaitSessionRestored) == ControlFrameAction::WaitSessionRestored);
    utassert(ControlFrameActionFor((u16)ControlCmd::Quit) == ControlFrameAction::RunOnUi);
    utassert(ControlFrameActionFor((u16)ControlCmd::CrashMe) == ControlFrameAction::RunOnUi);
    utassert(ControlFrameActionFor(1) == ControlFrameAction::RunOnUi);
    utassert(ControlCmdEndsListener((u16)ControlCmd::Quit));
    utassert(!ControlCmdEndsListener((u16)ControlCmd::CrashMe));
    utassert(!ControlCmdEndsListener(11));
}

void versioncheck_test() {
    utassert(IsValidProgramVersion(StrL("1")));
    utassert(IsValidProgramVersion(StrL("1.1")));
    utassert(IsValidProgramVersion(StrL("1.1.1\r\n")));
    utassert(IsValidProgramVersion(StrL("2662")));

    utassert(!IsValidProgramVersion(StrL("1.1b")));
    utassert(!IsValidProgramVersion(StrL("1..1")));
    utassert(!IsValidProgramVersion(StrL("1.1\r\n.1")));

    utassert(CompareProgramVersion(StrL("0.9.3.900"), StrL("0.9.3")) > 0);
    utassert(CompareProgramVersion(StrL("1.09.300"), StrL("1.09.3")) > 0);
    utassert(CompareProgramVersion(StrL("1.9.1"), StrL("1.09.3")) < 0);
    utassert(CompareProgramVersion(StrL("1.2.0"), StrL("1.2")) == 0);
    utassert(CompareProgramVersion(StrL("1.3.0"), StrL("2662")) < 0);
}

void hexstrTest() {
    u8 buf[6] = {1, 2, 33, 255, 0, 18};
    u8 buf2[6]{};
    TempStr s = str::MemToHexTemp(Str((const char*)buf, dimofi(buf)));
    utassert(str::Eq(s, StrL("010221ff0012")));
    bool ok = str::HexToMem(s, Str((char*)buf2, dimofi(buf2)));
    utassert(ok);
    utassert(MemEq(buf, buf2, dimofi(buf)));

    FILETIME ft1{123, 456}, ft2;
    s = str::MemToHexTemp(Str((const char*)&ft1, sizeofi(ft1)));
    str::HexToMem(s, Str((char*)&ft2, sizeofi(ft2)));
    DWORD diff = FileTimeDiffInSecs(ft1, ft2);
    utassert(0 == diff);
    utassert(FileTimeEq(ft1, ft2));

    s = str::MemToHexTemp(Str());
    utassert(str::Eq(s, StrL("")));
    ok = str::HexToMem(s, Str());
    utassert(ok);
}

static void assertSerializedColor(Color c, Str s) {
    TempStr s2 = SerializeColorTemp(c);
    utassert(str::Eq(s2, s));
}

void colorTest() {
    Color c = 0;
    bool ok = ParseColor(&c, StrL("0x01020304"));
    utassert(ok);
    assertSerializedColor(c, StrL("#01020304"));

    ok = ParseColor(&c, StrL("#01020304"));
    utassert(ok);
    assertSerializedColor(c, StrL("#01020304"));

    Color c2 = MkRgba(2, 3, 4, 1);
    assertSerializedColor(c2, StrL("#01020304"));
    utassert(c == c2);

    c2 = MkRgba(5, 7, 6, 8);
    assertSerializedColor(c2, StrL("#08050706"));
    ok = ParseColor(&c, StrL("#08050706"));
    utassert(ok);
    utassert(c == c2);
}

static void assertGoToNextPage3(int cmdId) {
    auto* cmd = FindCustomCommand(cmdId);
    utassert(cmd->origId == CmdGoToNextPage);
    auto* arg = GetCommandArg(cmd, kCmdArgN);
    utassert(arg->intVal == 3);
}

void parseCommandsTest() {
    CommandArg* arg;

    {
        // names match case-insensitively, so a re-cased name keeps old shortcuts working
        utassert(GetCommandIdByName(StrL("CmdOpenWithFoxit")) == CmdOpenWithFoxit);
        utassert(GetCommandIdByName(StrL("CmdOpenWithFoxIt")) == CmdOpenWithFoxit);
        utassert(GetCommandIdByName(StrL("cmdopenwithfoxitphantom")) == CmdOpenWithFoxitPhantom);
    }
    {
        auto* cmd = CreateCommandFromDefinition(StrL(" CmdCreateAnnotHighlight   #00ff00 openEdit copytoclipboard"));
        utassert(cmd->origId == CmdCreateAnnotHighlight);

        arg = GetCommandArg(cmd, kCmdArgColor);
        utassert(arg != nullptr);
        arg = GetCommandArg(cmd, kCmdArgOpenEdit);
        utassert(arg != nullptr);
        utassert(GetCommandBoolArg(cmd, kCmdArgOpenEdit, false) == true);
        utassert(GetCommandBoolArg(cmd, kCmdArgCopyToClipboard, false) == true);
    }
    {
        auto* cmd = CreateCommandFromDefinition(StrL(" CmdCreateAnnotHighlight   #00ff00 OpenEdit=yes"));
        utassert(cmd->origId == CmdCreateAnnotHighlight);

        utassert(GetCommandArg(cmd, kCmdArgColor) != nullptr);
        utassert(GetCommandArg(cmd, kCmdArgOpenEdit) != nullptr);
        utassert(GetCommandBoolArg(cmd, kCmdArgOpenEdit, false) == true);
    }
    {
        auto* cmd = CreateCommandFromDefinition(StrL(" CmdCreateAnnotHighlight   #00ff00 OpenEdit=no"));
        utassert(cmd->origId == CmdCreateAnnotHighlight);

        utassert(GetCommandArg(cmd, kCmdArgColor) != nullptr);
        utassert(GetCommandArg(cmd, kCmdArgOpenEdit) != nullptr);
        utassert(GetCommandBoolArg(cmd, kCmdArgOpenEdit, true) == false);
    }
    {
        auto* cmd = CreateCommandFromDefinition(StrL("CmdCreateAnnotHighlight OpenEdit=bogus"));
        utassert(cmd == nullptr);
    }
    {
        auto* cmd = CreateCommandFromDefinition(StrL("CmdCreateAnnotHighlight OpenEdit: bogus"));
        utassert(cmd == nullptr);
    }
    {
        {
            auto* cmd = CreateCommandFromDefinition(StrL("CmdGoToNextPage 3"));
            assertGoToNextPage3(cmd->id);
        }
        {
            auto* cmd = CreateCommandFromDefinition(StrL("CmdGoToNextPage n 3"));
            assertGoToNextPage3(cmd->id);
        }
        {
            auto* cmd = CreateCommandFromDefinition(StrL("CmdGoToNextPage n: 3"));
            assertGoToNextPage3(cmd->id);
        }
        {
            auto* cmd = CreateCommandFromDefinition(StrL("CmdGoToNextPage n=3"));
            assertGoToNextPage3(cmd->id);
        }
    }
    {
        Str argStr = StrL(R"("C:\Program Files\FoxitReader\FoxitReader.exe" /A page=%p "%1)");
        Str s = str::JoinTemp(StrL("CmdExec   "), argStr);
        auto* cmd = CreateCommandFromDefinition(s);
        utassert(cmd->origId == CmdExec);
        auto* cmd2 = FindCustomCommand(cmd->id);
        utassert(cmd == cmd2);
        arg = GetCommandArg(cmd, kCmdArgExe);
        utassert(str::Eq(arg->strVal, argStr));
    }
    {
        Str argStr = StrL(R"("C:\Program Files\FoxitReader\FoxitReader.exe" /A page=%p "%1)");
        Str s = str::JoinTemp(StrL("CmdExec  filter: *.jpeg "), argStr);
        auto* cmd = CreateCommandFromDefinition(s);
        utassert(cmd->origId == CmdExec);
        auto* cmd2 = FindCustomCommand(cmd->id);
        utassert(cmd == cmd2);
        arg = GetCommandArg(cmd, kCmdArgExe);
        utassert(str::Eq(arg->strVal, argStr));
        arg = GetCommandArg(cmd, kCmdArgFilter);
        utassert(str::Eq(arg->strVal, StrL("*.jpeg")));
    }
}

void DocPropertiesTest() {
    // gPropNames round-trips: first (Title=1), a middle one (FocalLength35mm=27)
    // and the last property (ImagePath=53), both directions.
    utassert(str::Eq(PropNameTemp(DocProp::Title), StrL("title")));
    utassert(str::Eq(PropNameTemp(DocProp::FocalLength35mm), StrL("focalLength35mm")));
    utassert(str::Eq(PropNameTemp(DocProp::ImagePath), StrL("imagePath")));
    utassert(str::Eq(PropNameTemp(DocProp::CreationDate), StrL("creationDate")));
}

void JsMenuTest() {
    // \xNN is a code point, UTF-8 encoded like \u00NN
    StrVec items;
    Vec<int> levels;
    utassert(ParseJsPopUpMenuItems(StrL("app.popUpMenu('caf\\xe9', 'a\\u00e9');"), items, levels));
    utassert(len(items) == 2);
    utassert(str::Eq(items[0], StrL("caf\xc3\xa9")));
    utassert(str::Eq(items[1], StrL("a\xc3\xa9")));
}

void ParseFileArgsTest() {
    FileArgs* fa = ParseFileArgs(StrL("C:\\foo.pdf?page=4"));
    utassert(fa && str::Eq(fa->cleanPath, StrL("C:\\foo.pdf")) && fa->pageNumber == 4);
    delete fa;
    utassert(!ParseFileArgs(StrL("C:\\foo.pdf")));
    utassert(!ParseFileArgs(StrL("\\\\?\\C:\\foo.pdf")));
    // a garbled drive letter: no file before the '?'
    utassert(!ParseFileArgs(StrL("?:\\foo.pdf")));
}

#if OS_WIN
void ParseCommandLineTest() {
    {
        Flags i;
        WStr cmd =
            WStrL(L"SumatraPDF.exe -sendmeafile-url http://localhost:8080 -sendmeafile-api-key test-key foo.pdf");
        ParseFlags(GetPermArena(), cmd, i);
        utassert(str::Eq(i.sendMeAFileUrl, StrL("http://localhost:8080")));
        utassert(str::Eq(i.sendMeAFileApiKey, StrL("test-key")));
        utassert(len(i.fileNames) == 1 && str::Eq(i.fileNames[0], StrL("foo.pdf")));
        utassert(!str::Contains(CommandLineForLog(ToUtf8Temp(cmd)), StrL("test-key")));

        SetSendMeAFileOverrides(i.sendMeAFileUrl, i.sendMeAFileApiKey);
        utassert(str::Eq(SendMeAFileUrl(), i.sendMeAFileUrl));
        utassert(str::Eq(SendMeAFileUploadKeyTemp(), i.sendMeAFileApiKey));
        SetSendMeAFileOverrides({}, {});
        utassert(str::Eq(SendMeAFileUrl(), StrL("https://sendmeafile.arslexis.io")));
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), WStrL(L"SumatraPDF.exe -sendmeafile-api-key -for-testing -sendmeafile-url"), i);
        utassert(i.forTesting);
        utassert(len(i.sendMeAFileApiKey) == 0 && len(i.sendMeAFileUrl) == 0);
        utassert(len(i.fileNames) == 0);
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SteadfastPDF.exe -upgrade-portable-copy \"C:\\My books\\Reader.exe\" -upgrade-installed-from-reader sha256:abcd", i);
        utassert(str::Eq(i.portableUpdateTarget, StrL("C:\\My books\\Reader.exe")));
        utassert(str::Eq(i.upgradeInstalledFromReader, StrL("sha256:abcd")));
        utassert(!i.upgradeInstalled && !i.install && !i.installFromPortable && len(i.fileNames) == 0);
    }
    {
        Flags i;
        ParseFlags(GetPermArena(), L"SteadfastPDF.exe -upgrade-installed -install-dir \"C:\\Program Files\\SteadfastPDF\"", i);
        utassert(i.upgradeInstalled && !i.install && !i.installFromPortable && !i.silent);
        utassert(str::Eq(i.installDir, StrL("C:\\Program Files\\SteadfastPDF")));
        utassert(len(i.fileNames) == 0);
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SumatraPDF.exe -install -no-desktop-shortcut", i);
        utassert(i.install);
        utassert(i.noDesktopShortcut);
        utassert(0 == len(i.fileNames));
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SumatraPDF.exe -start-perf-log -log-perf-file c:\\tmp\\perf.txt foo.pdf", i);
        utassert(i.startPerfLog);
        utassert(str::Eq(i.perfLogFile, StrL("c:\\tmp\\perf.txt")));
        utassert(1 == len(i.fileNames));
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SumatraPDF.exe -bench foo.pdf", i);
        utassert(2 == len(i.pathsToBenchmark));
        utassert(str::Eq(StrL("foo.pdf"), i.pathsToBenchmark[0]));
        utassert(len(i.pathsToBenchmark[1]) == 0);
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SumatraPDF.exe -bench foo.pdf -fwdsearch-width 5", i);
        utassert(len(i.globalPrefArgs) == 2);
        Str s = i.globalPrefArgs[0];
        utassert(str::Eq(s, StrL("-fwdsearch-width")));
        s = i.globalPrefArgs[1];
        utassert(str::Eq(s, StrL("5")));
        utassert(2 == len(i.pathsToBenchmark));
        utassert(str::Eq(StrL("foo.pdf"), i.pathsToBenchmark[0]));
        utassert(len(i.pathsToBenchmark[1]) == 0);
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SumatraPDF.exe -bench bar.pdf loadonly", i);
        utassert(2 == len(i.pathsToBenchmark));
        utassert(str::Eq(StrL("bar.pdf"), i.pathsToBenchmark[0]));
        utassert(str::Eq(StrL("loadonly"), i.pathsToBenchmark[1]));
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SumatraPDF.exe -bench bar.pdf 1 -set-color-range 0x123456 #abCDef", i);
        utassert(len(i.globalPrefArgs) == 3);
        utassert(2 == len(i.pathsToBenchmark));
        utassert(str::Eq(StrL("bar.pdf"), i.pathsToBenchmark[0]));
        utassert(str::Eq(StrL("1"), i.pathsToBenchmark[1]));
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SumatraPDF.exe -bench bar.pdf 1-5,3   -bench some.pdf 1,3,8-34", i);
        utassert(4 == len(i.pathsToBenchmark));
        utassert(str::Eq(StrL("bar.pdf"), i.pathsToBenchmark[0]));
        utassert(str::Eq(StrL("1-5,3"), i.pathsToBenchmark[1]));
        utassert(str::Eq(StrL("some.pdf"), i.pathsToBenchmark[2]));
        utassert(str::Eq(StrL("1,3,8-34"), i.pathsToBenchmark[3]));
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SumatraPDF.exe -presentation -bgcolor 0xaa0c13 foo.pdf -invert-colors bar.pdf", i);
        utassert(true == i.enterPresentation);
        utassert(true == i.invertColors);
        utassert(2 == len(i.fileNames));
        utassert(0 == i.fileNames.Find(StrL("foo.pdf")));
        utassert(1 == i.fileNames.Find(StrL("bar.pdf")));
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SumatraPDF.exe -bg-color 0xaa0c13 -invertcolors rosanna.pdf", i);
        utassert(true == i.invertColors);
        utassert(1 == len(i.fileNames));
        utassert(0 == i.fileNames.Find(StrL("rosanna.pdf")));
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), LR"(SumatraPDF.exe "foo \" bar \\.pdf" un\"quoted.pdf)", i);
        utassert(2 == len(i.fileNames));
        utassert(0 == i.fileNames.Find(StrL(R"(foo " bar \\.pdf)")));
        utassert(1 == i.fileNames.Find(StrL(R"(un"quoted.pdf)")));
    }

    {
        Flags i;
        ParseFlags(
            GetPermArena(),
            L"SumatraPDF.exe -page 37 -view continuousfacing -zoom fitcontent -scroll 45,1234         -reuse-instance",
            i);
        utassert(0 == len(i.fileNames));
        utassert(i.pageNumber == 37);
        utassert(i.startView == DisplayMode::ContinuousFacing);
        utassert(i.startZoom == kZoomFitContent);
        utassert(i.startScroll.x == 45 && i.startScroll.y == 1234);
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), LR"(SumatraPDF.exe -view "single page" -zoom 237.45 -scroll -21,-1)", i);
        utassert(0 == len(i.fileNames));
        utassert(i.startView == DisplayMode::SinglePage);
        utassert(i.startZoom == 237.45f);
        utassert(i.startScroll.x == -21 && i.startScroll.y == -1);
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SumatraPDF.exe -zoom 35%", i);
        utassert(0 == len(i.fileNames));
        utassert(i.startZoom == 35.f);
    }

    {
        Flags i;
        ParseFlags(GetPermArena(), L"SumatraPDF.exe -zoom fit-content", i);
        utassert(i.startZoom == kZoomFitContent);
        utassert(0 == len(i.fileNames));
    }
}
#endif

// 8-byte signature, IHDR length and type, then big-endian width and height
static Str PngHeaderTemp(u32 dx, u32 dy) {
    u8 d[24] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
    for (int i = 0; i < 4; i++) {
        d[16 + i] = (u8)(dx >> (24 - i * 8));
        d[20 + i] = (u8)(dy >> (24 - i * 8));
    }
    return str::DupTemp(Str((const char*)d, (int)sizeof(d)));
}

void PngSizeTest() {
    utassert(PngSizeFromData(PngHeaderTemp(150, 212)) == Size(150, 212));
    utassert(PngSizeFromData(PngHeaderTemp(0x7fffffff, 1)) == Size(0x7fffffff, 1));

    Str png = PngHeaderTemp(150, 212);
    utassert(PngSizeFromData(Str(png.s, 23)).IsEmpty());
    Str notPng = str::DupTemp(png);
    notPng.s[1] = 'X';
    utassert(PngSizeFromData(notPng).IsEmpty());
    utassert(PngSizeFromData(PngHeaderTemp(0, 212)).IsEmpty());
    utassert(PngSizeFromData(PngHeaderTemp(150, 0)).IsEmpty());
    utassert(PngSizeFromData(PngHeaderTemp(0x80000000, 212)).IsEmpty());
    utassert(PngSizeFromData(PngHeaderTemp(150, 0xffffffff)).IsEmpty());

    // an unreadable cache file must not pass for a thumbnail of either type
    Settings* prevSettings = gSettings;
    if (!gSettings) {
        gSettings = NewSettings({});
    }
    Str prevType = gSettings->thumbnailsType;
    for (Str type : {StrL("full"), StrL("legacy")}) {
        gSettings->thumbnailsType = type;
        utassert(!ThumbnailSizeMatchesType(Size()));
        utassert(!ThumbnailSizeMatchesType(Size(-1, 100)));
    }
    gSettings->thumbnailsType = prevType;
    if (!prevSettings) {
        DeleteSettings(gSettings);
        gSettings = nullptr;
    }
}

void HexViewTest() {
    {
        // the range ends at the last byte shown
        HexView hex;
        hex.size = 0x1000;
        hex.top = 0x100;
        TempStr want = fmt("%s - %s of", HexOffsetTemp(0x100, hex.size), HexOffsetTemp(0x1FF, hex.size));
        utassert(str::StartsWith(HexPositionTemp(&hex, 0x100), want));
    }
    u64 v = 0;
    utassert(HexParseOffset(StrL("31"), &v) && v == 31);
    utassert(HexParseOffset(StrL("0x1F"), &v) && v == 31);
    utassert(HexParseOffset(StrL("1Fh"), &v) && v == 31);
    utassert(HexParseOffset(StrL("1f"), &v) && v == 31);
    utassert(HexParseOffset(StrL(" 0X10 "), &v) && v == 16);
    utassert(HexParseOffset(StrL("0xFFFFFFFFFFFFFFFF"), &v) && v == ~(u64)0);
    utassert(!HexParseOffset(StrL(""), &v) && !HexParseOffset(StrL("0x"), &v) && !HexParseOffset(StrL("zz"), &v));
    utassert(!HexParseOffset(StrL("0x1FFFFFFFFFFFFFFFF"), &v));
    utassert(!HexParseOffset(StrL("-1"), &v));

    utassert(str::Eq(HexOffsetTemp(0x1F, 100), StrL("1F")));
    utassert(str::Eq(HexOffsetTemp(3, 0x1001), StrL("0003")));
    utassert(str::Eq(HexOffsetTemp(0x100, 0x100), StrL("100")));
    utassert(str::Eq(HexOffsetTemp(0, 0), StrL("0")));
    utassert(str::Eq(HexOffsetTemp(0x1F, 0x100000001ULL), StrL("00000001F")));
    utassert(HexOffsetDigits(~(u64)0) == 16);

    // 8 offset digits, 2 gaps of 16 px and 32 bytes of 4 chars, at 8 px a char
    utassert(HexPerRowFor(7 * 8 + 32 + 4 * 32 * 8, 8, 16, 8) == 32);
    utassert(HexPerRowFor(7 * 8 + 32 + 4 * 32 * 8 - 1, 8, 16, 8) == 28);
    utassert(HexPerRowFor(10, 8, 16, 8) == kHexMinPerRow && HexPerRowFor(100000, 8, 16, 8) == kHexMaxPerRow);

    const u8 row[16] = {0x41, 0x42, 0, 0x7F, 0x20, 0xFF, 6, 7, 8, 9, 10, 11, 12, 13, 14, 0x7E};
    utassert(str::Eq(HexBytesTemp(row, 16, 16), StrL("41 42 00 7F 20 FF 06 07 08 09 0A 0B 0C 0D 0E 7E")));
    utassert(str::Eq(HexBytesTemp(row, 3, 4), StrL("41 42 00   ")));
    utassert(str::Eq(HexCharsTemp(row, 16), StrL("AB.. ..........~")));
    utassert(str::Eq(HexColumnsHeaderTemp(4), StrL("00 01 02 03")));

    utassert(HexClampTop(0, 0, 10, 16) == 0);
    utassert(HexClampTop(1000, 100, 40, 16) == 0);
    // 10 rows of 16, 4 shown: the last top is row 6
    utassert(HexClampTop(1000, 160, 4, 16) == 96);
    utassert(HexClampTop(17, 160, 4, 16) == 16);
    utassert(HexClampTop(1000, 161, 4, 16) == 112);
    u64 huge = 1ULL << 40;
    utassert(HexClampTop(huge, huge, 10, 16) == huge - 160);

    // bytes come from the right place across pieces of the file
    TempStr path = GetTempFilePathTemp(StrL("hexview"));
    int size = kHexCacheBytes * 3 + 7;
    u8* data = AllocArray<u8>(size);
    for (int i = 0; i < size; i++) {
        data[i] = (u8)(i * 31 + (i >> 8));
    }
    utassert(file::WriteFile(path, Str((char*)data, size)));
    HexView* hex = HexViewOpen(path);
    utassert(hex && hex->size == (u64)size);
    const int ats[] = {0, 16, kHexCacheBytes - 8, kHexCacheBytes, kHexCacheBytes * 2 + 100, size - 16, 32, size - 3};
    for (int at : ats) {
        const u8* got = nullptr;
        int want = std::min(64, size - at);
        int n = HexBytesAt(hex, (u64)at, &got, 64);
        utassert(n == want && memcmp(got, data + at, (size_t)n) == 0);
    }
    const u8* none = nullptr;
    utassert(HexBytesAt(hex, (u64)size + 100, &none, 16) == 0);
    hex->rows = 4;
    utassert(HexViewGoTo(hex, 100) && hex->top == 96 && hex->mark == 100);
    utassert(!HexViewGoTo(hex, (u64)size));
    utassert(HexViewGoTo(hex, (u64)size - 1));
    HexScrollPages(hex, -1);
    utassert(hex->top == HexLastTop(hex) - 3 * 16);
    HexViewFree(hex);
    free(data);
    file::Delete(path);
    utassert(!HexViewOpen(path));
}

void SumatraPDFWebTest() {
#if !OS_WASM
    utassert(!OnlineSessionConnected());
    u32 reqId = 0;
    TempStr err;
    constexpr Str key = StrL("so_abcdefghij_0123456789abcdef0123456789abcdef");
    utassert(!StartOnlineList(key, &reqId, {}, &err) && reqId == 0);
    utassert(!StartOnlineUpload(key, StrL("local.pdf"), &reqId, {}, &err) && reqId == 0);
    utassert(!StartOnlineDownload(key, StrL("remote.pdf"), 1, &reqId, {}, &err) && reqId == 0);
    utassert(!StartOnlineDelete(key, StrL("remote.pdf"), &reqId, {}, &err) && reqId == 0);
    SetOnlineSessionConnected(true);
    utassert(OnlineSessionConnected());
    SetProcessOfflineMode(true);
    utassert(!OnlineSessionConnected());
    utassert(!StartOnlineVerify(key, &reqId, {}, &err) && reqId == 0);
    utassert(len(OnlineLoginUrlTemp()) == 0);
    SetProcessOfflineMode(false);
    // An unsupported, explicitly configured server must not fall through
    // to the production service. No network request or worker is started.
    Settings* previous = gSettings;
    gSettings = NewSettings(StrL("OnlineServer = https://wrong.invalid\nOnlineApiKey = so_abcdefghij_0123456789abcdef0123456789abcdef\n"));
    utassert(len(OnlineLoginUrlTemp()) == 0);
    utassert(len(OnlineAccountTemp()) == 0);
    utassert(!StartOnlineList(key, &reqId, {}, &err) && reqId == 0);
    utassert(!StartOnlineVerify(key, &reqId, {}, &err) && reqId == 0);
    DeleteSettings(gSettings);
    gSettings = previous;
    OnlineVerifyResult forbidden;
    forbidden.status = kHttpStatusForbidden;
    utassert(str::Contains(OnlineVerifyMsgTemp(&forbidden), StrL("HTTP 403")));
    OnlineJobResult denied;
    denied.status = kHttpStatusForbidden;
    DWORD lastStatus = 0;
    TempStr msg;
    utassert(OnlineJobFailed(&denied, &lastStatus, &msg) && lastStatus == kHttpStatusForbidden);
    utassert(str::Contains(msg, StrL("HTTP 403")));
    utassert(!OnlineSessionConnected());
    // Refusal must not turn a missing permission into an automatic retry.
    utassert(!StartOnlineList(key, &reqId, {}, &err) && reqId == 0);
#endif
    utassert(IsOnlineApiKey(StrL("so_abcdefghij_0123456789abcdef0123456789abcdef")));
    utassert(!IsOnlineApiKey(StrL("")));
    utassert(!IsOnlineApiKey(StrL("so_abcdefghij_0123456789abcdef0123456789abcde")));
    utassert(!IsOnlineApiKey(StrL("xo_abcdefghij_0123456789abcdef0123456789abcdef")));
    utassert(!IsOnlineApiKey(StrL("so_abcdefghij-0123456789abcdef0123456789abcdef")));
    utassert(!IsOnlineApiKey(StrL("so_abcdefghi!_0123456789abcdef0123456789abcdef")));

    utassert(ValidUploadName(StrL("a b.pdf")));
    utassert(!ValidUploadName(StrL("")));
    utassert(!ValidUploadName(StrL(".")));
    utassert(!ValidUploadName(StrL("..")));
    utassert(!ValidUploadName(StrL("a/b")));
    utassert(!ValidUploadName(StrL("a\\b")));
    utassert(!ValidUploadName(StrL("a\nb")));

    Vec<OnlineListedFile> files;
    Str body = StrL("{\"files\":[{\"name\":\"a.pdf\",\"size\":12},{\"size\":5},{\"name\":\"b c.epub\"}]}");
    utassert(ParseOnlineFiles(body, files));
    utassert(len(files) == 2);
    utassert(str::Eq(files[0].name, StrL("a.pdf")) && files[0].size == 12);
    utassert(str::Eq(files[1].name, StrL("b c.epub")) && files[1].size == 0);
    FreeOnlineFiles(files);

    utassert(!ParseOnlineFiles(StrL("{\"files\":[{\"name\":"), files));
    utassert(len(files) == 0);

    utassert(!ParseOnlineFiles(StrL("{\"files\":[{\"name\":\"a.pdf\",\"size\":1.5}]}"), files));
    utassert(!ParseOnlineFiles(StrL("{\"files\":[{\"name\":\"a.pdf\",\"size\":-1}]}"), files));
    utassert(!ParseOnlineFiles(StrL("{\"files\":[{\"name\":\"a.pdf\",\"size\":9223372036854775808}]}"), files));
    utassert(len(files) == 0);
}

struct TestStreamReply {
    str::Builder data;
    int status = 0;
    int statusCalls = 0;
    int dataCalls = 0;
    AtomicBool gotData = false;
    bool statusBeforeData = true;
    bool stopAfterFirstChunk = false;

    HttpStreamCallbacks Callbacks() {
        return {
            this,
            [](void* ctx, int status) {
                auto* reply = (TestStreamReply*)ctx;
                reply->status = status;
                reply->statusCalls++;
            },
            [](void* ctx, Str bytes) {
                auto* reply = (TestStreamReply*)ctx;
                reply->statusBeforeData &= reply->statusCalls == 1;
                reply->data.Append(bytes);
                reply->dataCalls++;
                AtomicBoolSet(&reply->gotData, true);
                return !reply->stopAfterFirstChunk;
            },
        };
    }
};

struct SlowStreamRun {
    HttpStreamCancel cancel;
    TestStreamReply reply;
    Str url;
    bool ok = true;

    ~SlowStreamRun() { str::Free(url); }
};

static void RunSlowStream(SlowStreamRun* run) {
    run->ok = HttpPostStream(run->url, Str(), StrL("{}"), run->reply.Callbacks(), run->cancel);
}

static void CountProgress(int* calls, HttpProgress* p) {
    *calls += 1;
    utassert(p->nDownloaded > 0);
}

// HttpGet / HttpGetToFile: any url (no origin check), redirects followed
static void HttpGetTest(Str base) {
#if OS_WIN
    HttpRsp* rsp = HttpGet(fmt("%s/public-redirect", base));
    AutoDelete delRsp(rsp);
    utassert(rsp->ok);
    utassert(rsp->httpStatusCode == 200 && len(rsp->data) == 100000);
    HttpRsp* missing = HttpGet(fmt("%s/nope", base));
    AutoDelete delMissing(missing);
    utassert(!missing->ok);
    utassert(missing->httpStatusCode != 200);
    // no limit: all of a body over 1 MiB, not its first 1 MiB (#6670)
    HttpRsp* big = HttpGet(fmt("%s/public-2mb", base));
    AutoDelete delBig(big);
    utassert(big->ok);
    utassert(len(big->data) == (2 << 20));
    // over the limit: an error, not a short body that says it worked
    HttpRsp* capped = HttpGet(fmt("%s/public-2mb", base), 1 << 20);
    AutoDelete delCapped(capped);
    utassert(!capped->ok);
    utassert(capped->error == ERROR_FILE_TOO_LARGE);
    HttpRsp* exact = HttpGet(fmt("%s/public", base), 100000);
    AutoDelete delExact(exact);
    utassert(exact->ok);
    utassert(len(exact->data) == 100000);

    TempStr dest = GetTempFilePathTemp(StrL("sumatra-get-"));
    int calls = 0;
    auto cb = MkFunc1(CountProgress, &calls);
    utassert(HttpGetToFile(fmt("%s/public-redirect", base), dest, cb));
    utassert(file::GetSize(dest) == 100000);
    utassert(calls > 0);
    // over maxSize: fails and leaves no file
    file::Delete(dest);
    utassert(!HttpGetToFile(fmt("%s/public", base), dest, cb, 1000));
    utassert(file::GetSize(dest) < 0);
    utassert(!HttpGetToFile(fmt("%s/nope", base), dest, cb));
    utassert(file::GetSize(dest) < 0);
#else
    (void)base;
#endif
}

// HttpPostStream: ordered callbacks, early stop, and canceling a stalled reply.
static void HttpStreamTest(Str base) {
    Str url = fmt("%s/stream", base);
    {
        HttpStreamCancel cancel;
        TestStreamReply reply;
        utassert(HttpPostStream(url, Str(), StrL("{}"), reply.Callbacks(), cancel));
        utassert(reply.status == 200 && reply.statusCalls == 1 && reply.statusBeforeData);
        utassert(str::Eq(ToStr(reply.data), StrL("abc")));
    }
    {
        HttpStreamCancel cancel;
        TestStreamReply reply;
        reply.stopAfterFirstChunk = true;
        utassert(!HttpPostStream(url, Str(), StrL("{}"), reply.Callbacks(), cancel));
        utassert(reply.statusCalls == 1 && reply.statusBeforeData && reply.dataCalls == 1);
    }

    auto* run = new SlowStreamRun();
    run->url = str::Dup(fmt("%s/slowstream", base));
    ThreadHandle th = StartThread(MkFunc0(RunSlowStream, run), StrL("SlowStreamTest"));
    // let the first piece arrive, then cancel the read that waits for more
    for (int i = 0; i < 100 && !AtomicBoolGet(&run->reply.gotData); i++) {
        SleepInMs(20);
    }
    utassert(AtomicBoolGet(&run->reply.gotData));
    TimeStamp start = TimeGet();
    run->cancel.Cancel();
    bool joined = JoinThread(&th, 5000);
    utassert(joined);
    utassert(TimeSinceInMs(start) < 3000);
    if (joined) {
        utassert(!run->ok);
        utassert(str::Eq(ToStr(run->reply.data), StrL("x")));
        delete run;
    }
}

// All HTTP entry points are blocked before transport, including streamed POST
// and downloads that otherwise could touch the destination. The local server
// separately asserts that the probe endpoint received no request at all.
static void OfflineHttpGateTest(Str base, Str auth) {
    utassert(!ProcessOfflineMode() && ProcessHttpAllowed());
    utassert(IsExternalUri(StrL(" https://127.0.0.1/")));
    utassert(IsExternalUri(StrL("mailto:local-test@example.invalid")));
    utassert(IsExternalUri(StrL("file://example.invalid/path")));
    utassert(!IsExternalUri(StrL("/tmp/document.pdf")));
#if OS_WIN
    utassert(!IsExternalUri(StrL("C:\\Test\\document.pdf")));
#endif
    SetProcessOfflineMode(true);
    defer {
        SetProcessOfflineMode(false);
        SetProcessHttpAllowed(true);
    };
    utassert(!ProcessHttpAllowed());
    Str url = fmt("%s/offline-probe", base);
    constexpr Str kBody = StrL("local synthetic test");
    constexpr Str kType = StrL("text/plain");
    TempStr dest = GetTempFilePathTemp(StrL("offline-http-"));
    utassert(file::WriteFile(dest, kBody));
    defer {
        file::Delete(dest);
    };
    HttpRsp* rsps[] = {HttpGet(url),
                       HttpPostUrl(url, kType, auth, kBody),
                       HttpGetWithHeaders(url, auth),
                       HttpDeleteWithHeaders(url, auth),
                       HttpPostUrlNoRedirect(url, kType, auth, kBody),
                       HttpDownloadWithHeaders(url, auth, dest)};
    for (HttpRsp* rsp : rsps) {
        utassert(!rsp->ok && rsp->error != 0 && rsp->httpStatusCode == (DWORD)-1);
        delete rsp;
    }
    int calls = 0;
    utassert(!HttpGetToFile(url, dest, MkFunc1(CountProgress, &calls)) && calls == 0);
    TempStr data = file::ReadFileWithArena(dest, GetTempArena());
    utassert(str::Eq(data, kBody));
    utassert(!file::Exists(str::JoinTemp(dest, StrL(".part"))));
    TestStreamReply reply;
    HttpStreamCancel cancel;
    utassert(!HttpPostStream(url, auth, kBody, reply.Callbacks(), cancel));
    utassert(reply.statusCalls == 0 && reply.dataCalls == 0);
    SetProcessOfflineMode(false);
    SetProcessHttpAllowed(false);
    HttpRsp* denied = HttpGet(url);
    AutoDelete del(denied);
    utassert(!denied->ok);
    SetProcessHttpAllowed(true);
    utassert(ProcessHttpAllowed());
    HttpRsp* positive = HttpGet(fmt("%s/public", base));
    AutoDelete delPositive(positive);
    utassert(positive->ok && len(positive->data) == 100000);
}

// Run by tests/ad-hoc-http-transfer.ts, which serves 127.0.0.1:9332 and sets
// SUMATRA_TEST_HTTP_SERVER; otherwise there is nothing to talk to.
void HttpTransferTest() {
    if (!getenv("SUMATRA_TEST_HTTP_SERVER")) {
        return;
    }
    constexpr Str kBase = StrL("http://127.0.0.1:9332");
    constexpr Str kAuth = StrL("Authorization: Bearer tk-123");
    constexpr Str kBlob = StrL("application/octet-stream");
    constexpr DWORD kErrTooLarge = 223;

    utassert(OnlineURLAllowed(StrL("http://127.0.0.1:9332/x")));
    utassert(!OnlineURLAllowed(StrL("http://127.0.0.1:9333/x")));
    utassert(!OnlineURLAllowed(StrL("http://127.0.0.1:9332@evil.example/x")));

    HttpRsp* rsp = HttpGetWithHeaders(StrL("http://127.0.0.1:9333/api/files"), kAuth);
    AutoDelete delRsp(rsp);
    utassert(!rsp->ok);
    utassert(rsp->error != 0 && rsp->httpStatusCode == (DWORD)-1);

    HttpRsp* noAuth = HttpGetWithHeaders(fmt("%s/api/files", kBase), Str());
    AutoDelete delNoAuth(noAuth);
    utassert(!noAuth->ok);
    utassert(noAuth->httpStatusCode == 401 && noAuth->error == 0);

    HttpRsp* list = HttpGetWithHeaders(fmt("%s/api/files", kBase), kAuth);
    AutoDelete delList(list);
    utassert(list->ok);
    utassert(list->httpStatusCode == 200 && list->error == 0);
    utassert(str::IndexOf(ToStr(list->data), StrL("\"files\"")) >= 0);

    // a body cut short after the status line is a failure
    HttpRsp* cut = HttpGetWithHeaders(fmt("%s/truncated", kBase), kAuth);
    AutoDelete delCut(cut);
    utassert(!cut->ok);
    utassert(cut->error != 0);
    HttpRsp* cutPost = HttpPostUrlNoRedirect(fmt("%s/truncated", kBase), kBlob, kAuth, Str());
    AutoDelete delCutPost(cutPost);
    utassert(!cutPost->ok);
    utassert(cutPost->error != 0);
    HttpRsp* cutPost2 = HttpPostUrl(fmt("%s/truncated", kBase), kBlob, kAuth, Str());
    AutoDelete delCutPost2(cutPost2);
    utassert(!cutPost2->ok);
    utassert(cutPost2->error != 0);

    HttpRsp* redir = HttpGetWithHeaders(fmt("%s/redirect", kBase), kAuth);
    AutoDelete delRedir(redir);
    utassert(!redir->ok);
    utassert(redir->httpStatusCode == 302);

    Str payload = StrL("0123456789abcdef");
    HttpRsp* up = HttpPostUrlNoRedirect(fmt("%s/upload?name=a", kBase), kBlob, kAuth, payload);
    AutoDelete delUp(up);
    utassert(up->ok);
    utassert(up->httpStatusCode == 200);
    Str echo = ToStr(up->data);
    utassert(str::IndexOf(echo, StrL("\"len\":16")) >= 0);
    utassert(str::IndexOf(echo, StrL("\"ct\":\"application/octet-stream\"")) >= 0);
    utassert(str::IndexOf(echo, StrL("\"auth\":\"Bearer tk-123\"")) >= 0);

    HttpRsp* up401 = HttpPostUrlNoRedirect(fmt("%s/upload?name=a", kBase), kBlob, Str(), payload);
    AutoDelete delUp401(up401);
    utassert(!up401->ok);
    utassert(up401->httpStatusCode == 401);

    HttpRsp* upRedir = HttpPostUrlNoRedirect(fmt("%s/redirect", kBase), kBlob, kAuth, Str());
    AutoDelete delUpRedir(upRedir);
    utassert(!upRedir->ok);
    utassert(upRedir->httpStatusCode == 302);

    TempStr dest = GetTempFilePathTemp(StrL("sumatra-dl-"));
    utassert(len(dest) > 0);
    TempStr part = str::JoinTemp(dest, StrL(".part"));
    HttpRsp* dl = HttpDownloadWithHeaders(fmt("%s/file", kBase), kAuth, dest);
    AutoDelete delDl(dl);
    utassert(dl->ok);
    utassert(dl->httpStatusCode == 200 && dl->error == 0);
    utassert(file::GetSize(dest) == 100000);
    utassert(file::GetSize(part) < 0);

    // a failed download keeps the last good copy
    HttpRsp* dl404 = HttpDownloadWithHeaders(fmt("%s/missing", kBase), kAuth, dest);
    AutoDelete delDl404(dl404);
    utassert(!dl404->ok);
    utassert(dl404->httpStatusCode == 404);
    utassert(file::GetSize(dest) == 100000);

    HttpRsp* dlRedir = HttpDownloadWithHeaders(fmt("%s/redirect", kBase), kAuth, dest);
    AutoDelete delDlRedir(dlRedir);
    utassert(!dlRedir->ok);
    utassert(dlRedir->httpStatusCode == 302);
    utassert(file::GetSize(dest) == 100000);

    HttpRsp* dlBig = HttpDownloadWithHeaders(fmt("%s/big", kBase), kAuth, dest);
    AutoDelete delDlBig(dlBig);
    utassert(!dlBig->ok);
    utassert(dlBig->error == kErrTooLarge);
    utassert(file::GetSize(dest) == 100000);
    utassert(file::GetSize(part) < 0);

    file::Delete(dest);
    HttpStreamTest(kBase);
    HttpGetTest(kBase);
    OfflineHttpGateTest(kBase, kAuth);
}

// a 2x2 RGBA PNG
static const u8 kTinyPng[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xb6, 0x0d, 0x24, 0x00, 0x00, 0x00, 0x12, 0x49,
    0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x84, 0x19, 0xa0, 0xf4, 0x7f, 0x00, 0x43, 0xce,
    0x07, 0xf9, 0xfa, 0x81, 0x4a, 0xfd, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

// an ebook page render draws its images from the cache, decoding each once
void HtmlImageCacheTest() {
#if OS_WIN
    // the cache keeps GDI+ bitmaps; test_util doesn't start GDI+ otherwise
    ScopedGdiPlus gdiPlus;
#endif
    HtmlImageCache* cache = NewHtmlImageCache();
    Str png((char*)kTinyPng, (int)sizeof(kTinyPng));
    utassert(HtmlImageCacheHas(cache, png));
    utassert(HtmlImageCacheHas(cache, png));
    utassert(HtmlImageCacheDecodes(cache) == 1);

    // what doesn't decode isn't tried again either
    Str junk = StrL("not an image");
    utassert(!HtmlImageCacheHas(cache, junk));
    utassert(!HtmlImageCacheHas(cache, junk));
    utassert(HtmlImageCacheDecodes(cache) == 2);
    DeleteHtmlImageCache(cache);
}

// a page narrower than one character still lays out every character (used to hang)
void HtmlFormatterNarrowPageTest() {
#if OS_WIN
    ScopedGdiPlus gdiPlus;
#endif
    Arena* arena = ArenaNew();
    HtmlFormatterArgs args;
    args.pageDx = 2;
    args.pageDy = 1000;
    args.SetFontName(WStrL(L"Georgia"));
    args.fontSize = 12;
    args.textAllocator = arena;
    args.htmlStr = StrL("<p>Hello</p>");

    HtmlFormatter formatter(&args);
    Vec<HtmlPage*>* pages = formatter.FormatAllPages();
    str::Builder text;
    for (HtmlPage* page : *pages) {
        for (DrawInstr& di : page->instructions) {
            if (di.type == DrawInstrType::String) {
                text.Append(di.str);
            }
        }
    }
    utassert(str::Eq(ToStr(text), StrL("Hello")));
    DeleteVecMembers(*pages);
    delete pages;
    ArenaDelete(arena);
}

// the classic dialog, -print-to and the Windows 11 dialog all start from
// PrinterDefaults (the Windows 11 one used to ignore PrintDpi)
// orig only: ng's test_util doesn't link Print.cpp
#if OS_WIN && !defined(SUMATRA_NG)
void PrintAdvancedDefaultsTest() {
    Settings* prevSettings = gSettings;
    if (!gSettings) {
        gSettings = NewSettings({});
    }
    float prevDpi = gSettings->printerDefaults.printDpi;
    bool prevAutoRotate = gSettings->printerDefaults.autoRotate;
    gSettings->printerDefaults.printDpi = 300;
    gSettings->printerDefaults.autoRotate = false;

    Print_Advanced_Data advanced;
    SetPrintAdvancedDefaults(&advanced);
    utassert(advanced.dpiOverride == 300);
    utassert(!advanced.autoRotate);
    utassert(advanced.align == PrintAlignAdv::Center);

    // 1000x2000 paper with a margin of 50, a 400x600 page
    Size paper(1000, 2000);
    Rect printable(50, 50, 900, 1900);
    SizeF page(400, 600);
    // the printed page's position on the paper
    auto place = [&](RectF content) {
        Point pt = PlacePrintedPage(advanced, paper, printable, page, content);
        return Point(pt.x + printable.x, pt.y + printable.y);
    };
    RectF full(0, 0, 400, 600);
    RectF inner(100, 30, 200, 300);
    utassert(place(full) == Point(300, 700));
    utassert(ParsePrintAlign(StrL("top"), &advanced.align));
    // only what is drawn has to stay out of the paper's margin
    utassert(place(full) == Point(300, 50));
    utassert(place(inner) == Point(300, 20));
    utassert(ParsePrintAlign(StrL("TopLeft"), &advanced.align));
    utassert(place(full) == Point(50, 50));
    utassert(place(inner) == Point(0, 20));
    utassert(!ParsePrintAlign(StrL("bottom"), &advanced.align));
    utassert(advanced.align == PrintAlignAdv::TopLeft);
    advanced.centerHorizontally = true;
    utassert(place(full) == Point(300, 50));
    // 1:1 is at the corner of the paper
    advanced.align = PrintAlignAdv::Center;
    advanced.scale = PrintScaleAdv::None;
    utassert(place(full) == Point(300, 0));
    advanced.centerHorizontally = false;
    utassert(place(full) == Point(0, 0));

    gSettings->printerDefaults.printDpi = prevDpi;
    gSettings->printerDefaults.autoRotate = prevAutoRotate;
    if (!prevSettings) {
        DeleteSettings(gSettings);
        gSettings = nullptr;
    }
}
#endif

// an absolute link must carry its url so a click opens it in the browser
bool EngineEbook_UnitTestUrlLink() {
    Str xml = StrL(
        "<FictionBook xmlns:l=\"http://www.w3.org/1999/xlink\"><body><section>"
        "<p><a l:href=\"https://example.com/x\">link</a></p></section></body></FictionBook>");
    EngineBase* engine = CreateEngineFb2FromData(xml);
    if (!engine) {
        return false;
    }
    bool ok = false;
    for (IPageElement* el : engine->GetElements(1)) {
        IPageDestination* dest = el->AsLink();
        if (!dest || dest->GetKind() != kindDestinationLaunchURL) {
            continue;
        }
        ok = str::Eq(dest->GetValue(), StrL("https://example.com/x"));
    }
    engine->Release();
    return ok;
}
