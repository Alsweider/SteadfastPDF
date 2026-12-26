/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: Simplified BSD (see COPYING.BSD) */

#include "base/Base.h"
#include "base/Crypto.h"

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