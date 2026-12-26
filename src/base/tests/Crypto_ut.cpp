/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: Simplified BSD (see COPYING.BSD) */

#include "base/Base.h"
#include "base/Crypto.h"
#include "base/File.h"

#if OS_DARWIN
#include "base/MacTypesHide.h"
#include <Security/SecKeychain.h>
#include "base/MacTypesShow.h"
#endif

// must be last due to assert() over-write
#include "base/tests/UtAssert.h"

static bool TestDigestMD5(Str data, Str verify) {
    u8 digest[16];
    CalcMD5Digest(data, digest);
    TempStr hash = str::MemToHexTemp(Str((const char*)digest, dimofi(digest)));
    return str::Eq(hash, verify);
}

static bool TestDigestSHA1(Str data, Str verify) {
    u8 digest[20];
    CalcSHA1Digest(data, digest);
    TempStr hash = str::MemToHexTemp(Str((const char*)digest, dimofi(digest)));
    return str::Eq(hash, verify);
}

static bool TestDigestSHA2(Str data, Str verify) {
    u8 digest[32];
    CalcSHA2Digest(data, digest);
    TempStr hash = str::MemToHexTemp(Str((const char*)digest, dimofi(digest)));
    return str::Eq(hash, verify);
}

// Only the explicitly provisioned disposable CI stores may be locked by
// this test. Never lock the developer's normal login keyring.
static void TestLockedCredentialBackend(Str scope, Str purpose, Str sealed, Str secret) {
#if OS_DARWIN
    if (!getenv("STEADFAST_TEST_LOCKED_SECRETS")) return;
    printf("Native credential test: locked store must not prompt\n");
    fflush(stdout);
    Str plaintext;
    defer { FreeSecret(&plaintext); };
    const char* path = getenv("STEADFAST_TEST_KEYCHAIN");
    const char* password = getenv("STEADFAST_TEST_KEYCHAIN_PASSWORD");
    utassert(path && password && *path && *password);
    if (!path || !password || !*path || !*password) return;
    SecKeychainRef keychain = nullptr;
    OSStatus opened = SecKeychainOpen(path, &keychain);
    utassert(opened == errSecSuccess && keychain);
    if (opened != errSecSuccess || !keychain) return;
    defer { CFRelease(keychain); };
    Boolean originalInteraction = false;
    utassert(SecKeychainGetUserInteractionAllowed(&originalInteraction) == errSecSuccess);
    SecKeychainStatus state = 0;
    utassert(SecKeychainGetStatus(keychain, &state) == errSecSuccess && (state & kSecUnlockStateStatus));
    OSStatus locked = SecKeychainLock(keychain);
    utassert(locked == errSecSuccess);
    if (locked != errSecSuccess) return;
    auto unlock = [&] {
        return SecKeychainUnlock(keychain, (UInt32)strlen(password), password, true) == errSecSuccess;
    };
    utassert(SecKeychainGetStatus(keychain, &state) == errSecSuccess && !(state & kSecUnlockStateStatus));
    bool refused = !OpenLocalSecretWithoutPrompt(scope, purpose, sealed, &plaintext) && len(plaintext) == 0;
    FreeSecret(&plaintext);
    Boolean afterRefusal = !originalInteraction;
    utassert(SecKeychainGetUserInteractionAllowed(&afterRefusal) == errSecSuccess &&
             afterRefusal == originalInteraction);
    bool stillLocked = SecKeychainGetStatus(keychain, &state) == errSecSuccess && !(state & kSecUnlockStateStatus);
    bool unlocked = unlock();
    utassert(refused && stillLocked && unlocked);
    if (!refused || !stillLocked || !unlocked) return;
    bool reopened = OpenLocalSecretWithoutPrompt(scope, purpose, sealed, &plaintext) && str::Eq(plaintext, secret);
    utassert(reopened);
    Boolean afterReopen = !originalInteraction;
    utassert(SecKeychainGetUserInteractionAllowed(&afterReopen) == errSecSuccess &&
             afterReopen == originalInteraction);
    FreeSecret(&plaintext);
    // A caller which has already disabled interaction must not have it
    // re-enabled by a successful or missing non-interactive lookup.
    OSStatus disabled = SecKeychainSetUserInteractionAllowed(false);
    utassert(disabled == errSecSuccess);
    if (disabled == errSecSuccess) {
        defer { utassert(SecKeychainSetUserInteractionAllowed(originalInteraction) == errSecSuccess); };
        bool openedWithoutInteraction = OpenLocalSecretWithoutPrompt(scope, purpose, sealed, &plaintext) &&
                                        str::Eq(plaintext, secret);
        FreeSecret(&plaintext);
        Boolean afterDisabled = true;
        utassert(openedWithoutInteraction &&
                 SecKeychainGetUserInteractionAllowed(&afterDisabled) == errSecSuccess && !afterDisabled);
        utassert(!OpenLocalSecretWithoutPrompt(scope, StrL("other-purpose"), sealed, &plaintext) &&
                 len(plaintext) == 0);
        afterDisabled = true;
        utassert(SecKeychainGetUserInteractionAllowed(&afterDisabled) == errSecSuccess && !afterDisabled);
    }
    if (reopened) printf("Native credential test: locked store rejected, unlock verified\n");
    fflush(stdout);
#else
    (void)scope;
    (void)purpose;
    (void)sealed;
    (void)secret;
#endif
}

#if OS_LINUX
// Run these two phases as separate test_util invocations in the same private
// CI keyring, with the daemon restarted and unlocked between them. The
// gnome-keyring --unlock option is a startup operation, not a way to unlock
// an already running daemon. This also proves persistence across a restart
// without reusing a libsecret proxy or its cached service session.
bool TestLinuxLockedCredentialFixture(bool reopen) {
    const char* home = getenv("HOME");
    const char* testHome = getenv("STEADFAST_TEST_KEYRING_HOME");
    if (!getenv("STEADFAST_TEST_NATIVE_SECRETS") || !home || !testHome ||
        strcmp(home, testHome) != 0 || !getenv("DBUS_SESSION_BUS_ADDRESS")) return false;
    TempStr path = path::JoinTemp(Str(home), StrL("credential-lock-reference"));
    constexpr Str scope = StrL("org.example.SteadfastPDF.LockFixture");
    constexpr Str purpose = StrL("synthetic-locked-key");
    constexpr Str secret = StrL("synthetic-locked-store-canary");
    constexpr const char* lockedCheck =
        "gdbus call --session --dest org.freedesktop.secrets "
        "--object-path /org/freedesktop/secrets/aliases/default "
        "--method org.freedesktop.DBus.Properties.Get org.freedesktop.Secret.Collection Locked "
        "| grep -q '<true>'";
    constexpr const char* unlockedCheck =
        "gdbus call --session --dest org.freedesktop.secrets "
        "--object-path /org/freedesktop/secrets/aliases/default "
        "--method org.freedesktop.DBus.Properties.Get org.freedesktop.Secret.Collection Locked "
        "| grep -q '<false>'";
    Str sealed, plaintext;
    defer { FreeSecret(&sealed); FreeSecret(&plaintext); };
    if (system(unlockedCheck) != 0) return false;
    if (reopen) {
        sealed = file::ReadFile(path);
        if (!IsSealedLocalSecret(sealed) ||
            !OpenLocalSecretWithoutPrompt(scope, purpose, sealed, &plaintext) ||
            !str::Eq(plaintext, secret)) return false;
        FreeSecret(&plaintext);
        if (!RemoveLocalSecret(scope, purpose, sealed) ||
            OpenLocalSecretWithoutPrompt(scope, purpose, sealed, &plaintext) || len(plaintext) != 0 ||
            !file::Delete(path)) return false;
        printf("Native credential test: original secret reopened after isolated daemon restart and unlock\n");
        return true;
    }
    if (!SealLocalSecret(scope, purpose, secret, &sealed) || !IsSealedLocalSecret(sealed) ||
        str::Contains(sealed, secret) || !OpenLocalSecretWithoutPrompt(scope, purpose, sealed, &plaintext) ||
        !str::Eq(plaintext, secret) || !file::WriteFile(path, sealed)) return false;
    FreeSecret(&plaintext);
    int locked = system("gdbus call --session --dest org.freedesktop.secrets "
                        "--object-path /org/freedesktop/secrets --method org.freedesktop.Secret.Service.Lock "
                        R"cmd("['/org/freedesktop/secrets/aliases/default']" >/dev/null)cmd");
    if (locked != 0 || system(lockedCheck) != 0 ||
        OpenLocalSecretWithoutPrompt(scope, purpose, sealed, &plaintext) || len(plaintext) != 0 ||
        system(lockedCheck) != 0) return false;
    printf("Native credential test: locked Secret Service refused access without unlocking\n");
    return true;
}
#endif

static void TestLocalCredentialBackend() {
    constexpr Str scope = StrL("org.example.SteadfastPDF.CredentialTest");
    constexpr Str purpose = StrL("synthetic-key");
    Str plaintext;
    utassert(!OpenLocalSecret(scope, purpose, StrL("@local-secret:v99:invalid"), &plaintext));
    utassert(len(plaintext) == 0);
    Str sealed;
    utassert(!SealLocalSecret(scope, purpose, {}, &sealed));
    utassert(len(sealed) == 0);
    // The test uses only synthetic bytes. POSIX native tests run only in
    // explicitly prepared test keyrings, never the developer's own keychain.
    if (!OS_WIN && !getenv("STEADFAST_TEST_NATIVE_SECRETS")) return;
    if (OS_WASM) return;
    constexpr Str secret = StrL("synthetic-credential-test\nwith-utf8-\xc3\xa4");
    Str a, b;
    auto cleanup = [&] {
        if (len(a)) RemoveLocalSecret(scope, purpose, a);
        if (len(b)) RemoveLocalSecret(scope, purpose, b);
        str::Free(a);
        str::Free(b);
        FreeSecret(&plaintext);
    };
    defer { cleanup(); };
    printf("Native credential test: sealing synthetic data\n");
    fflush(stdout);
    bool okA = SealLocalSecret(scope, purpose, secret, &a);
    bool okB = SealLocalSecret(scope, purpose, secret, &b);
    utassert(okA && okB);
    if (!okA || !okB) return;
    utassert(IsSealedLocalSecret(a) && IsSealedLocalSecret(b));
    utassert(!str::Contains(a, secret) && !str::Contains(b, secret));
    utassert(!str::Eq(a, b));
    printf("Native credential test: opening stored data\n");
    fflush(stdout);
    utassert(OpenLocalSecret(scope, purpose, a, &plaintext) && str::Eq(plaintext, secret));
    FreeSecret(&plaintext);
    utassert(OpenLocalSecretWithoutPrompt(scope, purpose, a, &plaintext) && str::Eq(plaintext, secret));
    FreeSecret(&plaintext);
    utassert(!OpenLocalSecretWithoutPrompt(scope, StrL("other-purpose"), a, &plaintext) && len(plaintext) == 0);
    utassert(!OpenLocalSecret(scope, StrL("other-purpose"), a, &plaintext) && len(plaintext) == 0);
    utassert(!OpenLocalSecret(StrL("org.example.OtherApplication"), purpose, a, &plaintext) && len(plaintext) == 0);
    Str tampered = str::Dup(a);
    defer { str::Free(tampered); };
    tampered.s[len(tampered) - 1] = '!';
    utassert(!OpenLocalSecret(scope, purpose, tampered, &plaintext) && len(plaintext) == 0);
    TestLockedCredentialBackend(scope, purpose, a, secret);
    printf("Native credential test: removing synthetic item\n");
    fflush(stdout);
    utassert(RemoveLocalSecret(scope, purpose, b));
    if (!OS_WIN) {
        utassert(!OpenLocalSecret(scope, purpose, b, &plaintext) && len(plaintext) == 0);
    }
    str::FreePtr(&b);
    printf("Native credential backend exercised with synthetic data\n");
    fflush(stdout);
}

void CryptoUtilTest() {
    TestLocalCredentialBackend();
    utassert(TestDigestMD5(StrL(""), StrL("d41d8cd98f00b204e9800998ecf8427e")));
    utassert(
        TestDigestMD5(StrL("The quick brown fox jumps over the lazy dog"), StrL("9e107d9d372bb6826bd81d3542a419d6")));
    utassert(
        TestDigestMD5(StrL("The quick brown fox jumps over the lazy dog."), StrL("e4d909c290d0fb1ca068ffaddf22cbd0")));

    utassert(TestDigestSHA1(StrL(""), StrL("da39a3ee5e6b4b0d3255bfef95601890afd80709")));
    utassert(TestDigestSHA1(StrL("The quick brown fox jumps over the lazy dog"),
                            StrL("2fd4e1c67a2d28fced849ee1bb76e7391b93eb12")));
    utassert(TestDigestSHA1(StrL("The quick brown fox jumps over the lazy cog"),
                            StrL("de9f2c7fd25e1b3afad3e85a0bd17d9b100db4b3")));

    utassert(TestDigestSHA2(StrL(""), StrL("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855")));
    utassert(TestDigestSHA2(StrL("The quick brown fox jumps over the lazy dog"),
                            StrL("d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592")));
    utassert(TestDigestSHA2(StrL("The quick brown fox jumps over the lazy dog."),
                            StrL("ef537f25c895bfa782526529a9b63d97aa631564d5d789c2b765448c8635fb6c")));

    // basic sanity for p7m extractor (no real p7m data, just ensure no crash and empty on bad input)
    utassert(len(ExtractP7m(Str())) == 0);
    utassert(len(ExtractP7m(Str((char*)"not a p7m", 9))) == 0);
    utassert(len(ExtractP7m(Str((char*)"%PDF-1.4", 8))) == 0);
}