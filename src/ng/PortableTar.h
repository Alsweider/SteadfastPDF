/* Copyright 2027 the SteadfastPDF project authors. License: GPLv3 */
#pragma once

// The caller authenticates the compressed bytes first. Never pass an archive
// pathname to the filesystem. Only the executable is streamed to a private file.
#include "../../ext/a-libarchive/libarchive/archive.h"
#include "../../ext/a-libarchive/libarchive/archive_entry.h"
#include <stdio.h>
#include <string.h>

static bool ReadPortableTar(archive* a, const char* version, FILE* out) {
    char root[96];
    int n = snprintf(root, sizeof(root), "steadfastpdf-%s/", version);
    if (n <= 0 || n >= (int)sizeof(root) || !*version || strspn(version, "0123456789.-alph") != strlen(version)) {
        return false;
    }
    bool binary = false;
    bool marker = false;
    bool alias = false;
    long long total = 0;
    for (int i = 0; i < 128; i++) {
        archive_entry* e = nullptr;
        int rc = archive_read_next_header(a, &e);
        if (rc == ARCHIVE_EOF) {
            return binary && marker && alias && archive_filter_code(a, 0) == ARCHIVE_FILTER_XZ;
        }
        if (rc != ARCHIVE_OK || !e || archive_entry_hardlink(e)) {
            return false;
        }
        auto name = archive_entry_pathname(e);
        if (!name || strncmp(name, root, n) != 0 || strstr(name, "/../") || strstr(name, "/./") ||
            strstr(name, "//") || strchr(name, '\\')) {
            return false;
        }
        name += n;
        auto type = archive_entry_filetype(e);
        auto size = archive_entry_size(e);
        if (size < 0 || size > 256LL * 1024 * 1024 || (total += size) > 384LL * 1024 * 1024) {
            return false;
        }
        if (!strcmp(name, "usr/bin/SteadfastPDF")) {
            auto link = archive_entry_symlink(e);
            if (alias || type != AE_IFLNK || !link || strcmp(link, "steadfastpdf") != 0) {
                return false;
            }
            alias = true;
        } else if (!strcmp(name, "usr/share/steadfastpdf/package.txt")) {
            constexpr char expected[] = "Kind: tar\nKey: tar-x86_64\n";
            char data[sizeof(expected)]{};
            if (marker || type != AE_IFREG || size != (long long)sizeof(expected) - 1 ||
                archive_read_data(a, data, sizeof(data)) != size || strcmp(data, expected) != 0) {
                return false;
            }
            marker = true;
        } else if (!strcmp(name, "usr/bin/steadfastpdf")) {
            if (binary || type != AE_IFREG || size < 64 || !(archive_entry_perm(e) & 0100)) {
                return false;
            }
            char buf[32768];
            long long written = 0;
            while (written < size) {
                auto count = archive_read_data(a, buf, sizeof(buf));
                if (count <= 0 || count > size - written) {
                    return false;
                }
                // Little-endian ELF64, executable or PIE, EM_X86_64.
                if (!written && (count < 64 || memcmp(buf, "\177ELF\2\1\1", 7) ||
                    (buf[16] != 2 && buf[16] != 3) || buf[17] || buf[18] != 62 || buf[19])) {
                    return false;
                }
                if (fwrite(buf, 1, (size_t)count, out) != (size_t)count) {
                    return false;
                }
                written += count;
            }
            binary = true;
        } else if (type != AE_IFDIR && (type != AE_IFREG || strncmp(name, "usr/share/", 10) != 0)) {
            return false;
        }
    }
    return false;
}

static bool ExtractPortableTar(const void* bytes, size_t size, const char* version, FILE* out) {
    auto* a = archive_read_new();
    if (!a) {
        return false;
    }
    // ARCHIVE_WARN would indicate an external decompressor. Require the built-in decoder.
    bool ok = archive_read_support_filter_xz(a) == ARCHIVE_OK &&
              archive_read_support_format_tar(a) == ARCHIVE_OK &&
              archive_read_open_memory(a, bytes, size) == ARCHIVE_OK && ReadPortableTar(a, version, out);
    return archive_read_free(a) == ARCHIVE_OK && ok;
}
