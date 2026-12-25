/* Copyright 2022 the SumatraPDF project authors (see AUTHORS file).
   License: Simplified BSD (see COPYING.BSD) */

namespace lzma {

struct FileInfo {
    // public data
    u32 compressedSize;
    u32 uncompressedSize;
    u32 uncompressedCrc32;
    FILETIME ftModified;
    Str name;
    const u8* compressedData;
};

// translations + marked + pele + in-app manual assets share one LzSA
// The complete desktop fallback font set alone has 180 entries.
constexpr int kMaxLzmaArchiveFiles = 512;

struct SimpleArchive {
    int filesCount;
    FileInfo files[kMaxLzmaArchiveFiles];
};

bool IsSafeEntryName(Str name);
bool ParseSimpleArchive(const u8* archiveHeader, int dataLen, SimpleArchive* archiveOut);
int GetIdxFromName(SimpleArchive* archive, Str name);
u8* GetFileDataByIdx(SimpleArchive* archive, int idx, Arena* a);

} // namespace lzma
