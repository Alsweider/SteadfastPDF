/* Copyright 2026 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */

// ng: settings round-trip. The settings file format is part of the port's
// contract (agents.md), so the golden file in docs/test is orig's default
// serialization and must survive a load + save unchanged.

#include "base/Base.h"
#include "base/File.h"
#include "base/SettingsUtil.h"

#include "Settings.h"
#include "AppSettings.h"

// must be last due to assert() over-write
#include "base/tests/UtAssert.h"

// in src/tools/test_util.cpp
TempStr TestDocPathTemp(Str relPath);

void AppSettingsTest() {
    TempStr path = TestDocPathTemp(StrL("docs/test/SumatraPDF-settings.txt"));
    Str golden = file::ReadFile(path);
    utassert(len(golden) > 0);
    AutoCall freeGolden((void (*)(Str))str::Free, golden);

    // ng has no Windows scrollbars, so that orig default becomes smart
    TempStr expectLoaded = str::ReplaceTemp(golden, StrL("Scrollbars = windows"), StrL("Scrollbars = smart"));

    // The legacy fixture points to the website. Both kinds of saves write the offline help hint.
    expectLoaded = str::ReplaceTemp(
        expectLoaded, StrL("# For documentation, see https://www.sumatrapdfreader.org/settings/settings3-7.html"),
        StrL("# For documentation, press F1 in SteadfastPDF and open the Advanced settings index."));

    // SteadfastPDF adds periodic session saving and settings backups, enabled by default
    expectLoaded = str::ReplaceTemp(expectLoaded, StrL("RestoreSession = true"),
                                    StrL("RestoreSession = true\r\nSaveSessionInterval = 5\r\nCreateSettingsBackup = "
                                         "true\r\nOfflineMode = false\r\nEnableAI = false\r\nEnableOnlineTranslation = false"));

    // ng also sizes tabs to their names by default
    TempStr expect = str::ReplaceTemp(expectLoaded, StrL("TabsEqualWidth = true"), StrL("TabsEqualWidth = false"));

    // Tips are disabled by default in SteadfastPDF
    expect = str::ReplaceTemp(expect, StrL("ShowTips = true"), StrL("ShowTips = false"));

    // Fresh settings default to 10%; the legacy fixture's explicit 0 must round-trip unchanged.
    expect = str::ReplaceTemp(expect, StrL("ZoomIncrement = 0"), StrL("ZoomIncrement = 10"));

    // the defaults serialize to the golden file, with those substitutions
    Settings* def = NewSettings({});
    utassert(def != nullptr);
    utassert(!def->antiGravity.autoApprove);
    utassert(!def->grokBuild.alwaysApprove);
    utassert(!def->codexBuild.skipSandbox);
    // Update checks remain enabled by default; optional AI, translation and
    // the master offline mode are independent choices.
    utassert(def->checkForUpdates);
    utassert(!def->offlineMode && !def->enableAI && !def->enableOnlineTranslation);
    Str serialized = SerializeSettings(def, {}, SerializeOpt::All);
    utassert(str::Eq(serialized, expect));
    str::Free(serialized);
    DeleteSettings(def);

    // a load + save keeps explicit values (including ZoomIncrement = 0)
    Settings* loaded = NewSettings(golden);
    utassert(loaded != nullptr);
    Str out = SerializeSettings(loaded, golden, SerializeOpt::All);
    utassert(str::Eq(out, expectLoaded));
    str::Free(out);
    DeleteSettings(loaded);

    // Toggling the master switch must not rewrite the saved individual choices.
    Str enabled = StrL("OfflineMode = true\nCheckForUpdates = true\nEnableAI = true\nEnableOnlineTranslation = true\n");
    loaded = NewSettings(enabled);
    utassert(loaded && loaded->offlineMode && loaded->checkForUpdates && loaded->enableAI && loaded->enableOnlineTranslation);
    out = SerializeSettings(loaded, enabled, SerializeOpt::All);
    utassert(str::Contains(out, StrL("OfflineMode = true")));
    utassert(str::Contains(out, StrL("CheckForUpdates = true")));
    utassert(str::Contains(out, StrL("EnableAI = true")));
    utassert(str::Contains(out, StrL("EnableOnlineTranslation = true")));
    str::Free(out);
    DeleteSettings(loaded);

    // ng on Windows shares orig's settings file, and array elements don't keep
    // unknown keys: a save must not drop what orig wrote into a FileState
    Str withFile = StrL(
        "FileStates [\n"
        "\t[\n"
        "\t\tFilePath = C:\\doc.pdf\n"
        "\t\tPageNo = 3\n"
        "\t\tMeasurementScale = 2.5\n"
        "\t\tMeasurementUnit = mm\n"
        "\t]\n"
        "]\n");
    loaded = NewSettings(withFile);
    utassert(loaded != nullptr);
    out = SerializeSettings(loaded, withFile, SerializeOpt::All);
    utassert(str::Contains(out, StrL("MeasurementScale = 2.5")));
    utassert(str::Contains(out, StrL("MeasurementUnit = mm")));
    str::Free(out);
    DeleteSettings(loaded);
}
