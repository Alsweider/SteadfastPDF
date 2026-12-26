/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: Simplified BSD (see COPYING.BSD) */

void CalcMD5Digest(Str data, u8 digest[16]);
void CalcSHA1Digest(Str data, u8 digest[20]);
void CalcSHA2Digest(Str data, u8 digest[32]);

// SHA-1 of data given in pieces: Sha1Update() any number of times, then
// Sha1Finish(), which frees the hasher
struct Sha1Hasher;
Sha1Hasher* NewSha1Hasher();
void Sha1Update(Sha1Hasher*, Str data);
void Sha1Finish(Sha1Hasher*, u8 digest[20]);

Str ExtractP7m(Str d);

bool IsPEFileSigned(Str filePath);
TempStr GetExecutableSignerTemp(Str exePath);

// Native local credential protection. Call on a worker when the OS can need
// to unlock its credential store. A backend failure never returns plaintext
// as a substitute for protected storage. All nonempty output strings are
// owned by the caller; wipe and free revealed plaintext with FreeSecret().
inline bool IsSealedLocalSecret(Str value) {
    return str::StartsWith(value, StrL("@local-secret:"));
}
bool SealLocalSecret(Str scope, Str purpose, Str plaintext, Str* sealed);
bool OpenLocalSecret(Str scope, Str purpose, Str sealed, Str* plaintext);
// Read without asking to unlock or grant access to the OS store. May still
// involve IPC; native callers must not wait indefinitely on a UI thread.
bool OpenLocalSecretWithoutPrompt(Str scope, Str purpose, Str sealed, Str* plaintext);
bool RemoveLocalSecret(Str scope, Str purpose, Str sealed);
inline void WipeSecret(Str plaintext) {
    // Volatile writes must not be optimised away when freeing a secret.
    volatile char* p = plaintext.s;
    for (int i = 0; i < len(plaintext); i++) {
        p[i] = 0;
    }
}
inline void FreeSecret(Str* plaintext) {
    WipeSecret(*plaintext);
    str::FreePtr(plaintext);
}
