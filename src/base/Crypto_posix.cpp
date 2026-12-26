/* Copyright 2026 the SumatraPDF project authors (see AUTHORS file).
   License: Simplified BSD (see COPYING.BSD) */

#include "base/Base.h"
#include "base/Crypto.h"

#if OS_LINUX && defined(SUMATRA_HAVE_OPENSSL)
#include <openssl/err.h>
#include <openssl/pkcs7.h>
#elif OS_DARWIN
#include "base/MacTypesHide.h"
#include <Security/CMSDecoder.h>
#include <Security/SecItem.h>
#include <Security/SecKeychain.h>
#include <Security/SecRandom.h>
#include "base/MacTypesShow.h"
#endif
#if OS_LINUX
#include <dlfcn.h>
#include <sys/random.h>
#include <errno.h>
#endif

#if OS_DARWIN
#include <CommonCrypto/CommonDigest.h>

void CalcMD5Digest(Str data, u8 digest[16]) {
    CC_MD5(data.s, (CC_LONG)data.len, digest);
}

void CalcSHA1Digest(Str data, u8 digest[20]) {
    CC_SHA1(data.s, (CC_LONG)data.len, digest);
}

void CalcSHA2Digest(Str data, u8 digest[32]) {
    CC_SHA256(data.s, (CC_LONG)data.len, digest);
}

struct Sha1Hasher {
    CC_SHA1_CTX ctx;
};

Sha1Hasher* NewSha1Hasher() {
    auto* h = new Sha1Hasher();
    CC_SHA1_Init(&h->ctx);
    return h;
}

void Sha1Update(Sha1Hasher* h, Str data) {
    CC_SHA1_Update(&h->ctx, data.s, (CC_LONG)data.len);
}

void Sha1Finish(Sha1Hasher* h, u8 digest[20]) {
    CC_SHA1_Final(digest, &h->ctx);
    delete h;
}

#else
// Linux (and other non-Darwin POSIX): self-contained hashes so we don't
// require openssl headers for base/. mupdf still links -lcrypto separately.

static u32 Rol32(u32 x, int n) {
    return (x << n) | (x >> (32 - n));
}

static u32 LoadBE32(const u8* p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

static void StoreBE32(u8* p, u32 v) {
    p[0] = (u8)(v >> 24);
    p[1] = (u8)(v >> 16);
    p[2] = (u8)(v >> 8);
    p[3] = (u8)v;
}

static u32 LoadLE32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void StoreLE32(u8* p, u32 v) {
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
    p[2] = (u8)(v >> 16);
    p[3] = (u8)(v >> 24);
}

static void Md5Transform(u32 state[4], const u8 block[64]) {
    u32 a = state[0], b = state[1], c = state[2], d = state[3];
    u32 x[16];
    for (int i = 0; i < 16; i++) {
        x[i] = LoadLE32(block + (i * 4));
    }
#define MD5_F(x, y, z) ((x & y) | (~x & z))
#define MD5_G(x, y, z) ((x & z) | (y & ~z))
#define MD5_H(x, y, z) (x ^ y ^ z)
#define MD5_I(x, y, z) (y ^ (x | ~z))
#define MD5_STEP(f, a, b, c, d, xk, s, t) \
    a += f(b, c, d) + xk + t;             \
    a = Rol32(a, s) + b
    MD5_STEP(MD5_F, a, b, c, d, x[0], 7, 0xd76aa478);
    MD5_STEP(MD5_F, d, a, b, c, x[1], 12, 0xe8c7b756);
    MD5_STEP(MD5_F, c, d, a, b, x[2], 17, 0x242070db);
    MD5_STEP(MD5_F, b, c, d, a, x[3], 22, 0xc1bdceee);
    MD5_STEP(MD5_F, a, b, c, d, x[4], 7, 0xf57c0faf);
    MD5_STEP(MD5_F, d, a, b, c, x[5], 12, 0x4787c62a);
    MD5_STEP(MD5_F, c, d, a, b, x[6], 17, 0xa8304613);
    MD5_STEP(MD5_F, b, c, d, a, x[7], 22, 0xfd469501);
    MD5_STEP(MD5_F, a, b, c, d, x[8], 7, 0x698098d8);
    MD5_STEP(MD5_F, d, a, b, c, x[9], 12, 0x8b44f7af);
    MD5_STEP(MD5_F, c, d, a, b, x[10], 17, 0xffff5bb1);
    MD5_STEP(MD5_F, b, c, d, a, x[11], 22, 0x895cd7be);
    MD5_STEP(MD5_F, a, b, c, d, x[12], 7, 0x6b901122);
    MD5_STEP(MD5_F, d, a, b, c, x[13], 12, 0xfd987193);
    MD5_STEP(MD5_F, c, d, a, b, x[14], 17, 0xa679438e);
    MD5_STEP(MD5_F, b, c, d, a, x[15], 22, 0x49b40821);
    MD5_STEP(MD5_G, a, b, c, d, x[1], 5, 0xf61e2562);
    MD5_STEP(MD5_G, d, a, b, c, x[6], 9, 0xc040b340);
    MD5_STEP(MD5_G, c, d, a, b, x[11], 14, 0x265e5a51);
    MD5_STEP(MD5_G, b, c, d, a, x[0], 20, 0xe9b6c7aa);
    MD5_STEP(MD5_G, a, b, c, d, x[5], 5, 0xd62f105d);
    MD5_STEP(MD5_G, d, a, b, c, x[10], 9, 0x02441453);
    MD5_STEP(MD5_G, c, d, a, b, x[15], 14, 0xd8a1e681);
    MD5_STEP(MD5_G, b, c, d, a, x[4], 20, 0xe7d3fbc8);
    MD5_STEP(MD5_G, a, b, c, d, x[9], 5, 0x21e1cde6);
    MD5_STEP(MD5_G, d, a, b, c, x[14], 9, 0xc33707d6);
    MD5_STEP(MD5_G, c, d, a, b, x[3], 14, 0xf4d50d87);
    MD5_STEP(MD5_G, b, c, d, a, x[8], 20, 0x455a14ed);
    MD5_STEP(MD5_G, a, b, c, d, x[13], 5, 0xa9e3e905);
    MD5_STEP(MD5_G, d, a, b, c, x[2], 9, 0xfcefa3f8);
    MD5_STEP(MD5_G, c, d, a, b, x[7], 14, 0x676f02d9);
    MD5_STEP(MD5_G, b, c, d, a, x[12], 20, 0x8d2a4c8a);
    MD5_STEP(MD5_H, a, b, c, d, x[5], 4, 0xfffa3942);
    MD5_STEP(MD5_H, d, a, b, c, x[8], 11, 0x8771f681);
    MD5_STEP(MD5_H, c, d, a, b, x[11], 16, 0x6d9d6122);
    MD5_STEP(MD5_H, b, c, d, a, x[14], 23, 0xfde5380c);
    MD5_STEP(MD5_H, a, b, c, d, x[1], 4, 0xa4beea44);
    MD5_STEP(MD5_H, d, a, b, c, x[4], 11, 0x4bdecfa9);
    MD5_STEP(MD5_H, c, d, a, b, x[7], 16, 0xf6bb4b60);
    MD5_STEP(MD5_H, b, c, d, a, x[10], 23, 0xbebfbc70);
    MD5_STEP(MD5_H, a, b, c, d, x[13], 4, 0x289b7ec6);
    MD5_STEP(MD5_H, d, a, b, c, x[0], 11, 0xeaa127fa);
    MD5_STEP(MD5_H, c, d, a, b, x[3], 16, 0xd4ef3085);
    MD5_STEP(MD5_H, b, c, d, a, x[6], 23, 0x04881d05);
    MD5_STEP(MD5_H, a, b, c, d, x[9], 4, 0xd9d4d039);
    MD5_STEP(MD5_H, d, a, b, c, x[12], 11, 0xe6db99e5);
    MD5_STEP(MD5_H, c, d, a, b, x[15], 16, 0x1fa27cf8);
    MD5_STEP(MD5_H, b, c, d, a, x[2], 23, 0xc4ac5665);
    MD5_STEP(MD5_I, a, b, c, d, x[0], 6, 0xf4292244);
    MD5_STEP(MD5_I, d, a, b, c, x[7], 10, 0x432aff97);
    MD5_STEP(MD5_I, c, d, a, b, x[14], 15, 0xab9423a7);
    MD5_STEP(MD5_I, b, c, d, a, x[5], 21, 0xfc93a039);
    MD5_STEP(MD5_I, a, b, c, d, x[12], 6, 0x655b59c3);
    MD5_STEP(MD5_I, d, a, b, c, x[3], 10, 0x8f0ccc92);
    MD5_STEP(MD5_I, c, d, a, b, x[10], 15, 0xffeff47d);
    MD5_STEP(MD5_I, b, c, d, a, x[1], 21, 0x85845dd1);
    MD5_STEP(MD5_I, a, b, c, d, x[8], 6, 0x6fa87e4f);
    MD5_STEP(MD5_I, d, a, b, c, x[15], 10, 0xfe2ce6e0);
    MD5_STEP(MD5_I, c, d, a, b, x[6], 15, 0xa3014314);
    MD5_STEP(MD5_I, b, c, d, a, x[13], 21, 0x4e0811a1);
    MD5_STEP(MD5_I, a, b, c, d, x[4], 6, 0xf7537e82);
    MD5_STEP(MD5_I, d, a, b, c, x[11], 10, 0xbd3af235);
    MD5_STEP(MD5_I, c, d, a, b, x[2], 15, 0x2ad7d2bb);
    MD5_STEP(MD5_I, b, c, d, a, x[9], 21, 0xeb86d391);
#undef MD5_F
#undef MD5_G
#undef MD5_H
#undef MD5_I
#undef MD5_STEP
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

static void HashMd5(const u8* data, size_t len, u8 digest[16]) {
    u32 state[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    u8 block[64];
    size_t i = 0;
    for (; i + 64 <= len; i += 64) {
        Md5Transform(state, data + i);
    }
    size_t rem = len - i;
    memcpy(block, data + i, rem);
    block[rem] = 0x80;
    if (rem < 56) {
        memset(block + rem + 1, 0, 55 - rem);
    } else {
        memset(block + rem + 1, 0, 63 - rem);
        Md5Transform(state, block);
        memset(block, 0, 56);
    }
    u64 bits = (u64)len * 8;
    StoreLE32(block + 56, (u32)bits);
    StoreLE32(block + 60, (u32)(bits >> 32));
    Md5Transform(state, block);
    for (int k = 0; k < 4; k++) {
        StoreLE32(digest + (k * 4), state[k]);
    }
}

static void Sha1Transform(u32 state[5], const u8 block[64]) {
    u32 w[80];
    for (int i = 0; i < 16; i++) {
        w[i] = LoadBE32(block + (i * 4));
    }
    for (int i = 16; i < 80; i++) {
        w[i] = Rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    u32 a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
    for (int i = 0; i < 80; i++) {
        u32 f, k;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5a827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ed9eba1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8f1bbcdc;
        } else {
            f = b ^ c ^ d;
            k = 0xca62c1d6;
        }
        u32 temp = Rol32(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = Rol32(b, 30);
        b = a;
        a = temp;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

static void HashSha1(const u8* data, size_t len, u8 digest[20]) {
    u32 state[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    u8 block[64];
    size_t i = 0;
    for (; i + 64 <= len; i += 64) {
        Sha1Transform(state, data + i);
    }
    size_t rem = len - i;
    memcpy(block, data + i, rem);
    block[rem] = 0x80;
    if (rem < 56) {
        memset(block + rem + 1, 0, 55 - rem);
    } else {
        memset(block + rem + 1, 0, 63 - rem);
        Sha1Transform(state, block);
        memset(block, 0, 56);
    }
    u64 bits = (u64)len * 8;
    StoreBE32(block + 56, (u32)(bits >> 32));
    StoreBE32(block + 60, (u32)bits);
    Sha1Transform(state, block);
    for (int k = 0; k < 5; k++) {
        StoreBE32(digest + (k * 4), state[k]);
    }
}

static const u32 kSha256K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static void Sha256Transform(u32 state[8], const u8 block[64]) {
    u32 w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = LoadBE32(block + (i * 4));
    }
    for (int i = 16; i < 64; i++) {
        u32 s0 = Rol32(w[i - 15], 25) ^ Rol32(w[i - 15], 14) ^ (w[i - 15] >> 3);
        u32 s1 = Rol32(w[i - 2], 15) ^ Rol32(w[i - 2], 13) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u32 a = state[0], b = state[1], c = state[2], d = state[3];
    u32 e = state[4], f = state[5], g = state[6], h = state[7];
    for (int i = 0; i < 64; i++) {
        u32 S1 = Rol32(e, 26) ^ Rol32(e, 21) ^ Rol32(e, 7);
        u32 ch = (e & f) ^ (~e & g);
        u32 temp1 = h + S1 + ch + kSha256K[i] + w[i];
        u32 S0 = Rol32(a, 30) ^ Rol32(a, 19) ^ Rol32(a, 10);
        u32 maj = (a & b) ^ (a & c) ^ (b & c);
        u32 temp2 = S0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

static void HashSha256(const u8* data, size_t len, u8 digest[32]) {
    u32 state[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    u8 block[64];
    size_t i = 0;
    for (; i + 64 <= len; i += 64) {
        Sha256Transform(state, data + i);
    }
    size_t rem = len - i;
    memcpy(block, data + i, rem);
    block[rem] = 0x80;
    if (rem < 56) {
        memset(block + rem + 1, 0, 55 - rem);
    } else {
        memset(block + rem + 1, 0, 63 - rem);
        Sha256Transform(state, block);
        memset(block, 0, 56);
    }
    u64 bits = (u64)len * 8;
    StoreBE32(block + 56, (u32)(bits >> 32));
    StoreBE32(block + 60, (u32)bits);
    Sha256Transform(state, block);
    for (int k = 0; k < 8; k++) {
        StoreBE32(digest + (k * 4), state[k]);
    }
}

void CalcMD5Digest(Str data, u8 digest[16]) {
    HashMd5((const u8*)(data.s ? data.s : ""), (size_t)data.len, digest);
}

void CalcSHA1Digest(Str data, u8 digest[20]) {
    HashSha1((const u8*)(data.s ? data.s : ""), (size_t)data.len, digest);
}

void CalcSHA2Digest(Str data, u8 digest[32]) {
    HashSha256((const u8*)(data.s ? data.s : ""), (size_t)data.len, digest);
}

// HashSha1 in pieces: whole blocks go through Sha1Transform as they fill
struct Sha1Hasher {
    u32 state[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    u8 block[64]{};
    size_t blockLen = 0;
    u64 total = 0;
};

Sha1Hasher* NewSha1Hasher() {
    return new Sha1Hasher();
}

void Sha1Update(Sha1Hasher* h, Str data) {
    const u8* p = (const u8*)data.s;
    size_t n = (size_t)data.len;
    h->total += n;
    while (n > 0) {
        size_t take = 64 - h->blockLen;
        if (take > n) {
            take = n;
        }
        memcpy(h->block + h->blockLen, p, take);
        h->blockLen += take;
        p += take;
        n -= take;
        if (h->blockLen == 64) {
            Sha1Transform(h->state, h->block);
            h->blockLen = 0;
        }
    }
}

void Sha1Finish(Sha1Hasher* h, u8 digest[20]) {
    size_t rem = h->blockLen;
    h->block[rem] = 0x80;
    if (rem < 56) {
        memset(h->block + rem + 1, 0, 55 - rem);
    } else {
        memset(h->block + rem + 1, 0, 63 - rem);
        Sha1Transform(h->state, h->block);
        memset(h->block, 0, 56);
    }
    u64 bits = h->total * 8;
    StoreBE32(h->block + 56, (u32)(bits >> 32));
    StoreBE32(h->block + 60, (u32)bits);
    Sha1Transform(h->state, h->block);
    for (int k = 0; k < 5; k++) {
        StoreBE32(digest + (k * 4), h->state[k]);
    }
    delete h;
}

#endif

// Extracts the embedded content from a signed PKCS#7 / .p7m wrapper.
Str ExtractP7m(Str d) {
#if OS_LINUX && defined(SUMATRA_HAVE_OPENSSL)
    if (len(d) == 0) {
        return {};
    }
    const unsigned char* p = (const unsigned char*)d.s;
    PKCS7* p7 = d2i_PKCS7(nullptr, &p, len(d));
    if (!p7) {
        ERR_clear_error();
        return {};
    }
    BIO* content = BIO_new(BIO_s_mem());
    int flags = PKCS7_NOVERIFY | PKCS7_NOSIGS | PKCS7_BINARY;
    if (!content || PKCS7_verify(p7, nullptr, nullptr, nullptr, content, flags) != 1) {
        BIO_free(content);
        PKCS7_free(p7);
        ERR_clear_error();
        return {};
    }
    char* data = nullptr;
    long dataLen = BIO_get_mem_data(content, &data);
    Str out = dataLen > 0 && dataLen <= INT_MAX ? str::Dup(Str(data, (int)dataLen)) : Str{};
    BIO_free(content);
    PKCS7_free(p7);
    ERR_clear_error();
    return out;
#elif OS_DARWIN
    if (len(d) == 0) {
        return {};
    }
    CMSDecoderRef decoder = nullptr;
    OSStatus status = CMSDecoderCreate(&decoder);
    if (status == errSecSuccess) {
        status = CMSDecoderUpdateMessage(decoder, d.s, (size_t)len(d));
    }
    if (status == errSecSuccess) {
        status = CMSDecoderFinalizeMessage(decoder);
    }
    CFDataRef content = nullptr;
    if (status == errSecSuccess) {
        status = CMSDecoderCopyContent(decoder, &content);
    }
    Str out;
    if (status == errSecSuccess && content) {
        CFIndex n = CFDataGetLength(content);
        if (n > 0 && n <= INT_MAX) {
            out = str::Dup(Str((const char*)CFDataGetBytePtr(content), (int)n));
        }
    }
    if (content) {
        CFRelease(content);
    }
    if (decoder) {
        CFRelease(decoder);
    }
    return out;
#else
    (void)d;
    return {};
#endif
}

// Authenticode / PE signature helpers (Windows only; stubs return false/null on POSIX)
bool IsPEFileSigned(Str /*filePath*/) {
    return false;
}

TempStr GetExecutableSignerTemp(Str /*exePath*/) {
    return {};
}

// A keychain/Secret Service reference contains only a randomly generated ID.
// The OS stores the secret, and the app and purpose are part of its identity.
// Do not use any deterministic ID derived from the secret itself.
#if OS_DARWIN || OS_LINUX
constexpr int kMaxCredentialBytes = 64 * 1024;
static bool ValidCredentialContext(Str scope, Str purpose) {
    return len(scope) > 0 && len(scope) <= 256 && len(purpose) > 0 && len(purpose) <= 4096;
}

static TempStr NativeSecretPurposeTemp(Str purpose) {
    u8 hash[32];
    CalcSHA2Digest(purpose, hash);
    return str::MemToHexTemp(Str((char*)hash, sizeof(hash)));
}

static TempStr NewCredentialIdTemp() {
    u8 random[16]{};
#if OS_DARWIN
    if (SecRandomCopyBytes(kSecRandomDefault, sizeof(random), random) != errSecSuccess) {
        return {};
    }
#elif OS_LINUX
    size_t off = 0;
    while (off < sizeof(random)) {
        ssize_t n = getrandom(random + off, sizeof(random) - off, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return {};
        off += (size_t)n;
    }
#endif
    return str::MemToHexTemp(Str((char*)random, sizeof(random)));
}

static bool ValidCredentialId(Str id) {
    u8 bytes[16];
    return len(id) == sizeof(bytes) * 2 && str::HexToMem(id, Str((char*)bytes, sizeof(bytes)));
}
#endif

#if OS_DARWIN
constexpr Str kKeychainSecretPrefix = StrL("@local-secret:v1:keychain:");

// With the file-based macOS keychain, SecItemCopyMatching can ignore the
// per-query authentication UI flag. Serialize all credential operations
// while temporarily denying interaction in the legacy Keychain Services
// API. This never changes the keychain lock state or item access controls.
static Mutex gKeychainCredentialMutex;

static CFStringRef CredentialCFString(Str value) {
    return CFStringCreateWithBytes(kCFAllocatorDefault, (const UInt8*)value.s, len(value),
                                   kCFStringEncodingUTF8, false);
}

// Each operation constructs exactly one service/account query. Synchronisation
// is disabled; this is a local credential, not an iCloud entitlement.
static CFMutableDictionaryRef KeychainSecretQuery(Str scope, Str purpose, Str id) {
    TempStr service = fmt("%s.credentials.%s", scope, NativeSecretPurposeTemp(purpose));
    CFStringRef name = CredentialCFString(service);
    CFStringRef account = CredentialCFString(id);
    if (!name || !account) {
        if (name) CFRelease(name);
        if (account) CFRelease(account);
        return nullptr;
    }
    CFMutableDictionaryRef query = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                              &kCFTypeDictionaryValueCallBacks);
    if (query) {
        CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
        CFDictionarySetValue(query, kSecAttrService, name);
        CFDictionarySetValue(query, kSecAttrAccount, account);
        CFDictionarySetValue(query, kSecAttrSynchronizable, kCFBooleanFalse);
    }
    CFRelease(name);
    CFRelease(account);
    return query;
}

bool SealLocalSecret(Str scope, Str purpose, Str plaintext, Str* sealed) {
    *sealed = {};
    if (!ValidCredentialContext(scope, purpose) || len(plaintext) == 0 || len(plaintext) > kMaxCredentialBytes) {
        return false;
    }
    TempStr id = NewCredentialIdTemp();
    if (len(id) == 0) return false;
    CFMutableDictionaryRef query = KeychainSecretQuery(scope, purpose, id);
    if (!query) return false;
    defer { CFRelease(query); };
    CFDataRef value = CFDataCreateWithBytesNoCopy(kCFAllocatorDefault, (const UInt8*)plaintext.s, len(plaintext),
                                                 kCFAllocatorNull);
    if (!value) return false;
    defer { CFRelease(value); };
    CFDictionarySetValue(query, kSecValueData, value);
    ScopedMutex lock(&gKeychainCredentialMutex);
    if (SecItemAdd(query, nullptr) != errSecSuccess) return false;
    *sealed = str::Dup(str::JoinTemp(kKeychainSecretPrefix, id));
    return len(*sealed) > 0;
}

// The file-based keychain shim can still block when asking for data from
// a locked keychain, even with both interaction controls disabled. Restrict
// automatic reads to the currently unlocked, readable search-list members.
// Do not modify the user's search list or default keychain.
static bool RestrictToUnlockedKeychains(CFMutableDictionaryRef query) {
    CFArrayRef searchList = nullptr;
    OSStatus status = SecKeychainCopySearchList(&searchList);
    if (status != errSecSuccess || !searchList) {
        if (searchList) CFRelease(searchList);
        return false;
    }
    defer { CFRelease(searchList); };
    CFMutableArrayRef unlocked = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
    if (!unlocked) return false;
    defer { CFRelease(unlocked); };
    for (CFIndex i = 0; i < CFArrayGetCount(searchList); i++) {
        SecKeychainRef keychain = (SecKeychainRef)CFArrayGetValueAtIndex(searchList, i);
        SecKeychainStatus state = 0;
        if (SecKeychainGetStatus(keychain, &state) == errSecSuccess &&
            (state & kSecUnlockStateStatus) && (state & kSecReadPermStatus)) {
            CFArrayAppendValue(unlocked, keychain);
        }
    }
    if (CFArrayGetCount(unlocked) == 0) return false;
    CFDictionarySetValue(query, kSecMatchSearchList, unlocked);
    return true;
}

static bool OpenKeychainSecret(Str scope, Str purpose, Str sealed, Str* plaintext, bool allowPrompt) {
    *plaintext = {};
    if (!ValidCredentialContext(scope, purpose) || !str::TrimPrefix(sealed, kKeychainSecretPrefix) ||
        !ValidCredentialId(sealed)) return false;
    CFMutableDictionaryRef query = KeychainSecretQuery(scope, purpose, sealed);
    if (!query) return false;
    defer { CFRelease(query); };
    CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);
    if (allowPrompt) {
        gKeychainCredentialMutex.Lock();
    } else if (!gKeychainCredentialMutex.TryLock()) {
        // A deliberate unlock or another lookup may already be in progress.
        // Automatic document loading must not queue behind an interactive call.
        return false;
    }
    defer { gKeychainCredentialMutex.Unlock(); };

    Boolean priorInteraction = false;
    bool restoreInteraction = false;
    if (!allowPrompt) {
        // Keep the per-query protection as well as the legacy file-based
        // keychain's process-local interaction switch. If we cannot establish
        // the non-interactive policy, do not request the secret.
        CFDictionarySetValue(query, kSecUseAuthenticationUI, kSecUseAuthenticationUIFail);
        if (!RestrictToUnlockedKeychains(query)) return false;
        if (SecKeychainGetUserInteractionAllowed(&priorInteraction) != errSecSuccess) return false;
        if (priorInteraction) {
            if (SecKeychainSetUserInteractionAllowed(false) != errSecSuccess) return false;
            restoreInteraction = true;
        }
    }
    CFTypeRef value = nullptr;
    OSStatus status = SecItemCopyMatching(query, &value);
    // Restore precisely the previous state before releasing the mutex, even
    // when the key is locked, missing or rejected. Never enable interaction
    // when the caller had already disabled it.
    if (restoreInteraction && SecKeychainSetUserInteractionAllowed(priorInteraction) != errSecSuccess) {
        logf("Keychain: could not restore the previous interaction policy\n");
        if (value) CFRelease(value);
        return false;
    }
    if (status != errSecSuccess || !value) {
        if (value) CFRelease(value);
        return false;
    }
    defer { CFRelease(value); };
    if (CFGetTypeID(value) != CFDataGetTypeID()) return false;
    CFDataRef data = (CFDataRef)value;
    CFIndex n = CFDataGetLength(data);
    if (n <= 0 || n > kMaxCredentialBytes) return false;
    *plaintext = str::Dup(Str((const char*)CFDataGetBytePtr(data), (int)n));
    return len(*plaintext) > 0;
}

bool OpenLocalSecret(Str scope, Str purpose, Str sealed, Str* plaintext) {
    return OpenKeychainSecret(scope, purpose, sealed, plaintext, true);
}

bool OpenLocalSecretWithoutPrompt(Str scope, Str purpose, Str sealed, Str* plaintext) {
    return OpenKeychainSecret(scope, purpose, sealed, plaintext, false);
}

bool RemoveLocalSecret(Str scope, Str purpose, Str sealed) {
    if (!ValidCredentialContext(scope, purpose) || !str::TrimPrefix(sealed, kKeychainSecretPrefix) ||
        !ValidCredentialId(sealed)) return false;
    CFMutableDictionaryRef query = KeychainSecretQuery(scope, purpose, sealed);
    if (!query) return false;
    defer { CFRelease(query); };
    ScopedMutex lock(&gKeychainCredentialMutex);
    OSStatus status = SecItemDelete(query);
    return status == errSecSuccess || status == errSecItemNotFound;
}

#elif OS_LINUX
// libsecret is optional at runtime. Use its public opaque schema constructor
// and functions rather than copying the SecretSchema ABI or linking a new
// mandatory shared library. There is deliberately no plaintext fallback.
constexpr Str kSecretServicePrefix = StrL("@local-secret:v1:secretservice:");
struct SecretServiceFns {
    void* lib = nullptr;
    void* (*schemaNew)(const char*, int, ...) = nullptr;
    void (*schemaUnref)(void*) = nullptr;
    int (*store)(const void*, const char*, const char*, const char*, void*, void**, ...) = nullptr;
    char* (*lookup)(const void*, void*, void**, ...) = nullptr;
    int (*clear)(const void*, void*, void**, ...) = nullptr;
    void (*passwordFree)(char*) = nullptr;
    void* (*attributesBuild)(const void*, ...) = nullptr;
    void* (*search)(void*, const void*, void*, int, void*, void**) = nullptr;
    void* (*listNthData)(void*, unsigned int) = nullptr;
    void (*listFreeFull)(void*, void (*)(void*)) = nullptr;
    void (*objectUnref)(void*) = nullptr;
    void (*hashTableUnref)(void*) = nullptr;
    void* (*itemSecret)(void*) = nullptr;
    const char* (*valueText)(void*) = nullptr;
    void (*valueUnref)(void*) = nullptr;
    bool ok = false;
    bool noPromptOk = false;

    SecretServiceFns() {
        lib = dlopen("libsecret-1.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!lib) return;
        schemaNew = (decltype(schemaNew))dlsym(lib, "secret_schema_new");
        schemaUnref = (decltype(schemaUnref))dlsym(lib, "secret_schema_unref");
        store = (decltype(store))dlsym(lib, "secret_password_store_sync");
        lookup = (decltype(lookup))dlsym(lib, "secret_password_lookup_sync");
        clear = (decltype(clear))dlsym(lib, "secret_password_clear_sync");
        passwordFree = (decltype(passwordFree))dlsym(lib, "secret_password_free");
        ok = schemaNew && schemaUnref && store && lookup && clear && passwordFree;
        attributesBuild = (decltype(attributesBuild))dlsym(lib, "secret_attributes_build");
        search = (decltype(search))dlsym(lib, "secret_service_search_sync");
        listNthData = (decltype(listNthData))dlsym(lib, "g_list_nth_data");
        listFreeFull = (decltype(listFreeFull))dlsym(lib, "g_list_free_full");
        objectUnref = (decltype(objectUnref))dlsym(lib, "g_object_unref");
        hashTableUnref = (decltype(hashTableUnref))dlsym(lib, "g_hash_table_unref");
        itemSecret = (decltype(itemSecret))dlsym(lib, "secret_item_get_secret");
        valueText = (decltype(valueText))dlsym(lib, "secret_value_get_text");
        valueUnref = (decltype(valueUnref))dlsym(lib, "secret_value_unref");
        noPromptOk = ok && attributesBuild && search && listNthData && listFreeFull && objectUnref &&
                     hashTableUnref && itemSecret && valueText && valueUnref;
        // Leave the library loaded: GLib may have registered types globally.
    }
};

static SecretServiceFns& SecretService() {
    static SecretServiceFns service;
    return service;
}

static void* SecretServiceSchema(SecretServiceFns& service, Str scope) {
    // SECRET_SCHEMA_NONE, SECRET_SCHEMA_ATTRIBUTE_STRING (official libsecret API).
    // Only the random ID and a hash of the purpose are public attributes.
    TempStr schemaName = fmt("%s.credentials", scope);
    return service.schemaNew(schemaName.s, 0, "id", 0, "purpose", 0, (const char*)nullptr);
}

bool SealLocalSecret(Str scope, Str purpose, Str plaintext, Str* sealed) {
    *sealed = {};
    if (!ValidCredentialContext(scope, purpose) || len(plaintext) == 0 || len(plaintext) > kMaxCredentialBytes) {
        return false;
    }
    SecretServiceFns& service = SecretService();
    if (!service.ok) return false;
    TempStr id = NewCredentialIdTemp();
    if (len(id) == 0) return false;
    void* schema = SecretServiceSchema(service, scope);
    if (!schema) return false;
    defer { service.schemaUnref(schema); };
    // libsecret's string API requires a NUL-terminated UTF-8 string.
    // Encode arbitrary bytes as hex inside the protected store, not on disk.
    Str encoded(AllocArray<char>(len(plaintext) * 2 + 1), len(plaintext) * 2);
    if (!encoded.s) return false;
    defer { FreeSecret(&encoded); };
    constexpr char kHex[] = "0123456789abcdef";
    for (int i = 0; i < len(plaintext); i++) {
        u8 byte = (u8)plaintext.s[i];
        encoded.s[2 * i] = kHex[byte >> 4];
        encoded.s[2 * i + 1] = kHex[byte & 15];
    }
    encoded.s[len(encoded)] = 0;
    TempStr context = NativeSecretPurposeTemp(purpose);
    TempStr label = fmt("%s credential", scope);
    if (!service.store(schema, nullptr, label.s, encoded.s, nullptr, nullptr, "id", id.s, "purpose", context.s,
                       (const char*)nullptr)) return false;
    *sealed = str::Dup(str::JoinTemp(kSecretServicePrefix, id));
    return len(*sealed) > 0;
}

static bool DecodeSecretServiceValue(const char* encoded, Str* plaintext) {
    if (!encoded) return false;
    size_t n = strlen(encoded);
    if (n == 0 || n > kMaxCredentialBytes * 2 || n % 2) return false;
    Str decoded(AllocArray<char>((int)n / 2 + 1), (int)n / 2);
    if (!decoded.s) return false;
    decoded.s[len(decoded)] = 0;
    if (!str::HexToMem(Str(encoded, (int)n), decoded)) {
        FreeSecret(&decoded);
        return false;
    }
    *plaintext = decoded;
    return true;
}

static bool OpenSecretServiceValue(Str scope, Str purpose, Str sealed, Str* plaintext, bool allowPrompt) {
    *plaintext = {};
    if (!ValidCredentialContext(scope, purpose) || !str::TrimPrefix(sealed, kSecretServicePrefix) ||
        !ValidCredentialId(sealed)) return false;
    SecretServiceFns& service = SecretService();
    if (!service.ok || (!allowPrompt && !service.noPromptOk)) return false;
    void* schema = SecretServiceSchema(service, scope);
    if (!schema) return false;
    defer { service.schemaUnref(schema); };
    TempStr id = str::DupTemp(sealed);
    TempStr context = NativeSecretPurposeTemp(purpose);
    if (allowPrompt) {
        char* encoded = service.lookup(schema, nullptr, nullptr, "id", id.s, "purpose", context.s, (const char*)nullptr);
        if (!encoded) return false;
        defer { service.passwordFree(encoded); };
        return DecodeSecretServiceValue(encoded, plaintext);
    }
    void* attrs = service.attributesBuild(schema, "id", id.s, "purpose", context.s, (const char*)nullptr);
    if (!attrs) return false;
    defer { service.hashTableUnref(attrs); };
    // libsecret documents LOAD_SECRETS=8 and UNLOCK=4. Never include
    // UNLOCK for automatic PDF loads. A locked item has no loaded value.
    constexpr int kLoadUnlockedSecrets = 8;
    void* list = service.search(nullptr, schema, attrs, kLoadUnlockedSecrets, nullptr, nullptr);
    if (!list) return false;
    defer { service.listFreeFull(list, service.objectUnref); };
    void* item = service.listNthData(list, 0);
    if (!item) return false;
    void* secret = service.itemSecret(item);
    if (!secret) return false;
    defer { service.valueUnref(secret); };
    return DecodeSecretServiceValue(service.valueText(secret), plaintext);
}

bool OpenLocalSecret(Str scope, Str purpose, Str sealed, Str* plaintext) {
    return OpenSecretServiceValue(scope, purpose, sealed, plaintext, true);
}

bool OpenLocalSecretWithoutPrompt(Str scope, Str purpose, Str sealed, Str* plaintext) {
    return OpenSecretServiceValue(scope, purpose, sealed, plaintext, false);
}

bool RemoveLocalSecret(Str scope, Str purpose, Str sealed) {
    if (!ValidCredentialContext(scope, purpose) || !str::TrimPrefix(sealed, kSecretServicePrefix) ||
        !ValidCredentialId(sealed)) return false;
    SecretServiceFns& service = SecretService();
    if (!service.ok) return false;
    void* schema = SecretServiceSchema(service, scope);
    if (!schema) return false;
    defer { service.schemaUnref(schema); };
    TempStr id = str::DupTemp(sealed);
    TempStr context = NativeSecretPurposeTemp(purpose);
    return service.clear(schema, nullptr, nullptr, "id", id.s, "purpose", context.s, (const char*)nullptr) != 0;
}

#else
// The browser-hosted reader has a separate storage and session model.
bool SealLocalSecret(Str, Str, Str, Str* sealed) {
    *sealed = {};
    return false;
}
bool OpenLocalSecret(Str, Str, Str, Str* plaintext) {
    *plaintext = {};
    return false;
}
bool OpenLocalSecretWithoutPrompt(Str, Str, Str, Str* plaintext) {
    *plaintext = {};
    return false;
}
bool RemoveLocalSecret(Str, Str, Str) {
    return false;
}
#endif
