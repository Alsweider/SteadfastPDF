// Smoke test for the mupdf static library: opens a document and prints how
// many pages it has. With -js-throw / -js-oom it also checks that an error
// while form JavaScript runs doesn't escape on the JS engine's context.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mupdf/fitz.h"
#include "mupdf/pdf.h"

// Not empty: the linker would fold empty ones into mupdf's default lock
// functions, and fz_clone_context() refuses a context that has those.
static int gLockDepth = 0;

static void Lock(void*, int) {
    gLockDepth++;
}

static void Unlock(void*, int) {
    gLockDepth--;
}

static void ThrowingConsoleWrite(void* user, const char*) {
    fz_throw((fz_context*)user, FZ_ERROR_GENERIC, "console write failed");
}

static pdf_js_console gThrowingConsole = {nullptr, nullptr, nullptr, nullptr, ThrowingConsoleWrite};

// size of the one allocation -js-oom fails: the copy of a kOomValueLen
// character event.value, which nothing else in mupdf happens to ask for
constexpr size_t kOomValueLen = 5000;
constexpr size_t kOomAllocSize = kOomValueLen + 1;

static void* OomMalloc(void*, size_t size) {
    if (size == kOomAllocSize) {
        return nullptr;
    }
    return malloc(size);
}

static void* OomRealloc(void*, void* p, size_t size) {
    return realloc(p, size);
}

static void OomFree(void*, void* p) {
    free(p);
}

enum class JsFault {
    ConsoleThrows,
    ValueCopyOom,
};

// Loads page 1 on a cloned context, the way a render thread does: the JS
// engine keeps the context it was enabled with, which has no fz_try here.
static int JsFaultTest(const char* path, JsFault fault) {
    // cloning needs lock callbacks; this test has one thread
    fz_locks_context locks = {nullptr, Lock, Unlock};
    fz_alloc_context oomAlloc = {nullptr, OomMalloc, OomRealloc, OomFree};
    fz_alloc_context* alloc = fault == JsFault::ValueCopyOom ? &oomAlloc : nullptr;
    fz_context* ctx = fz_new_context(alloc, &locks, FZ_STORE_DEFAULT);
    if (!ctx) {
        fprintf(stderr, "fz_new_context() failed\n");
        return 1;
    }
    fz_document* doc = nullptr;
    fz_var(doc);
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        doc = fz_open_document(ctx, path);
        pdf_document* pdf = pdf_document_from_fz_document(ctx, doc);
        pdf_enable_js(ctx, pdf);
        if (fault == JsFault::ConsoleThrows) {
            pdf_js_set_console(ctx, pdf, &gThrowingConsole, ctx);
        }
    }
    fz_catch(ctx) {
        fprintf(stderr, "%s: %s\n", path, fz_caught_message(ctx));
        fz_drop_document(ctx, doc);
        fz_drop_context(ctx);
        return 1;
    }

    fz_context* clone = fz_clone_context(ctx);
    if (!clone) {
        fprintf(stderr, "fz_clone_context() failed\n");
        fz_drop_document(ctx, doc);
        fz_drop_context(ctx);
        return 1;
    }
    int res = 0;
    fz_try(clone) {
        fz_drop_page(clone, fz_load_page(clone, doc, 0));
    }
    fz_catch(clone) {
        fprintf(stderr, "%s: %s\n", path, fz_caught_message(clone));
        // running out of memory may fail the page, but on the caller's context
        res = fault == JsFault::ValueCopyOom ? 0 : 1;
    }
    fz_drop_context(clone);
    fz_drop_document(ctx, doc);
    fz_drop_context(ctx);
    if (res == 0) {
        printf("%s: JavaScript error contained\n", path);
    }
    return res;
}

// Recovery snapshots must preserve unsaved edits and the normal save/undo state.
static bool CheckSnapshot(fz_context* ctx, const char* path, const char* firstText, const char* secondText,
                          const char* password) {
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    bool ok = false;
    fz_var(doc);
    fz_var(page);
    fz_var(ok);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, path);
        if (password) {
            if (!pdf_needs_password(ctx, doc) || pdf_authenticate_password(ctx, doc, "wrong-test-password") ||
                !pdf_authenticate_password(ctx, doc, password))
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "snapshot failed encryption check");
        } else if (pdf_needs_password(ctx, doc)) {
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "unexpected encryption");
        }
        page = pdf_load_page(ctx, doc, 0);
        pdf_annot* a = pdf_first_annot(ctx, page);
        bool first = false;
        bool second = secondText == nullptr;
        int n = 0;
        for (; a; a = pdf_next_annot(ctx, a)) {
            const char* text = pdf_annot_contents(ctx, a);
            if (text && strcmp(text, firstText) == 0) first = true;
            if (text && secondText && strcmp(text, secondText) == 0) second = true;
            ++n;
        }
        ok = first && second && n == (secondText ? 2 : 1) && pdf_count_pages(ctx, doc) == 1 &&
             !pdf_was_repaired(ctx, doc);
    }
    fz_always(ctx) {
        fz_drop_page(ctx, (fz_page*)page);
        pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) {
        fprintf(stderr, "CheckSnapshot: %s\n", fz_caught_message(ctx));
    }
    return ok;
}

static void RequireRecovery(fz_context* ctx, bool condition, const char* message) {
    if (!condition) fz_throw(ctx, FZ_ERROR_GENERIC, "%s", message);
}
struct RecoveryState {
    int pos, steps, sections, xrefLen, xrefBase, saveInProgress, disallowNewIncrements;
    int64_t startxref;
};
static RecoveryState CaptureRecoveryState(fz_context* ctx, pdf_document* doc) {
    RecoveryState state{};
    state.pos = pdf_undoredo_state(ctx, doc, &state.steps);
    state.sections = doc->num_incremental_sections;
    state.xrefLen = pdf_xref_len(ctx, doc);
    state.xrefBase = doc->xref_base;
    state.saveInProgress = doc->save_in_progress;
    state.disallowNewIncrements = doc->disallow_new_increments;
    state.startxref = doc->startxref;
    return state;
}
static void RequireStateUnchanged(fz_context* ctx, pdf_document* doc, RecoveryState original) {
    auto now = CaptureRecoveryState(ctx, doc);
    RequireRecovery(ctx,
                    now.pos == original.pos && now.steps == original.steps && now.sections == original.sections &&
                        now.xrefLen == original.xrefLen && now.xrefBase == original.xrefBase &&
                        now.saveInProgress == original.saveInProgress &&
                        now.disallowNewIncrements == original.disallowNewIncrements &&
                        now.startxref == original.startxref,
                    "checkpoint changed live document state");
    RequireRecovery(ctx, pdf_has_unsaved_changes(ctx, doc), "checkpoint cleared dirty flag");
}
struct FailingRecoveryOut {
    int64_t count = 0;
    int64_t limit = 0;
    bool injected = false;
};
static void FailRecoveryWrite(fz_context* ctx, void* opaque, const void*, size_t n) {
    auto* out = static_cast<FailingRecoveryOut*>(opaque);
    if ((int64_t)n > out->limit - out->count) {
        out->injected = true;
        fz_throw(ctx, FZ_ERROR_SYSTEM, "intentional recovery write failure");
    }
    out->count += (int64_t)n;
}
static int64_t TellRecoveryWrite(fz_context*, void* opaque) {
    return static_cast<FailingRecoveryOut*>(opaque)->count;
}
static void TestRecoveryFailure(fz_context* ctx, pdf_document* doc, int64_t limit) {
    auto before = CaptureRecoveryState(ctx, doc);
    FailingRecoveryOut state{};
    state.limit = limit;
    fz_output* out = nullptr;
    bool threw = false;
    fz_var(out);
    fz_var(threw);
    fz_var(state);
    fz_try(ctx) {
        out = fz_new_output(ctx, 0, &state, FailRecoveryWrite, nullptr, nullptr);
        out->tell = TellRecoveryWrite;
        pdf_write_snapshot(ctx, doc, out);
        fz_close_output(ctx, out);
    }
    fz_always(ctx) {
        fz_drop_output(ctx, out);
    }
    fz_catch(ctx) {
        threw = true;
        fz_ignore_error(ctx);
    }
    RequireRecovery(ctx, threw && state.injected, "failed to exercise actual output failure");
    RequireStateUnchanged(ctx, doc, before);
}
static int ExtendedSnapshotProbe(const char* original, const char* dir, const char* password) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) return 1;
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    pdf_annot* a = nullptr;
    pdf_annot* b = nullptr;
    bool ok = false;
    fz_var(doc);
    fz_var(page);
    fz_var(a);
    fz_var(b);
    fz_var(ok);
    char path[2048];
    fz_try(ctx) {
        doc = pdf_open_document(ctx, original);
        if (password && !pdf_authenticate_password(ctx, doc, password))
            fz_throw(ctx, FZ_ERROR_GENERIC, "fixture password invalid");
        pdf_enable_journal(ctx, doc);
        page = pdf_load_page(ctx, doc, 0);
        pdf_begin_operation(ctx, doc, "first edit");
        a = pdf_create_annot(ctx, page, PDF_ANNOT_TEXT);
        pdf_set_annot_contents(ctx, a, "first unsaved note");
        pdf_set_annot_rect(ctx, a, {20, 20, 50, 50});
        pdf_end_operation(ctx, doc);
        pdf_update_page(ctx, page);
        pdf_begin_operation(ctx, doc, "second edit");
        b = pdf_create_annot(ctx, page, PDF_ANNOT_TEXT);
        pdf_set_annot_contents(ctx, b, "second unsaved note");
        pdf_set_annot_rect(ctx, b, {60, 60, 90, 90});
        pdf_end_operation(ctx, doc);
        pdf_update_page(ctx, page);
        auto before = CaptureRecoveryState(ctx, doc);
        snprintf(path, sizeof(path), "%s/initial.pdf", dir);
        pdf_save_snapshot(ctx, doc, path);
        RequireStateUnchanged(ctx, doc, before);
        RequireRecovery(ctx, CheckSnapshot(ctx, path, "first unsaved note", "second unsaved note", password),
                        "initial snapshot lost annotations");
        snprintf(path, sizeof(path), "%s/repeat.pdf", dir);
        pdf_save_snapshot(ctx, doc, path);
        RequireStateUnchanged(ctx, doc, before);
        RequireRecovery(ctx, CheckSnapshot(ctx, path, "first unsaved note", "second unsaved note", password),
                        "repeat snapshot lost annotations");
        // An open operation must be rejected before the existing checkpoint is touched.
        bool busyRejected = false;
        fz_var(busyRejected);
        pdf_begin_operation(ctx, doc, "unfinished operation");
        fz_try(ctx) {
            pdf_save_snapshot(ctx, doc, path);
        }
        fz_catch(ctx) {
            busyRejected = true;
            fz_ignore_error(ctx);
        }
        pdf_end_operation(ctx, doc);
        RequireRecovery(ctx, busyRejected, "snapshot accepted an unfinished operation");
        RequireStateUnchanged(ctx, doc, before);
        RequireRecovery(ctx, CheckSnapshot(ctx, path, "first unsaved note", "second unsaved note", password),
                        "rejected snapshot changed prior checkpoint");
        char missingPath[2048];
        snprintf(missingPath, sizeof(missingPath), "%s/missing/never.pdf", dir);
        bool openFailed = false;
        fz_var(openFailed);
        fz_try(ctx) {
            pdf_save_snapshot(ctx, doc, missingPath);
        }
        fz_catch(ctx) {
            openFailed = true;
            fz_ignore_error(ctx);
        }
        RequireRecovery(ctx, openFailed, "expected output creation failure");
        RequireStateUnchanged(ctx, doc, before);
        // Failed output before and during the incremental update; never lose live edits.
        TestRecoveryFailure(ctx, doc, 1);
        TestRecoveryFailure(ctx, doc, doc->file_size + 64);
        RequireRecovery(ctx, CheckSnapshot(ctx, path, "first unsaved note", "second unsaved note", password),
                        "previous checkpoint was damaged");
        pdf_undo(ctx, doc);
        pdf_update_page(ctx, page);
        auto undone = CaptureRecoveryState(ctx, doc);
        RequireRecovery(ctx, undone.pos < undone.steps, "undo failed to preserve redo");
        snprintf(path, sizeof(path), "%s/undo.pdf", dir);
        pdf_save_snapshot(ctx, doc, path);
        RequireStateUnchanged(ctx, doc, undone);
        RequireRecovery(ctx, CheckSnapshot(ctx, path, "first unsaved note", nullptr, password),
                        "undo snapshot contents wrong");
        pdf_redo(ctx, doc);
        pdf_update_page(ctx, page);
        auto redone = CaptureRecoveryState(ctx, doc);
        snprintf(path, sizeof(path), "%s/redo.pdf", dir);
        pdf_save_snapshot(ctx, doc, path);
        RequireStateUnchanged(ctx, doc, redone);
        RequireRecovery(ctx, CheckSnapshot(ctx, path, "first unsaved note", "second unsaved note", password),
                        "redo snapshot contents wrong");
        pdf_annot* first = pdf_first_annot(ctx, page);
        pdf_annot* second = first ? pdf_next_annot(ctx, first) : nullptr;
        RequireRecovery(ctx, second != nullptr, "redo failed to restore live annotations");
        pdf_begin_operation(ctx, doc, "change and delete");
        pdf_set_annot_contents(ctx, first, "changed unsaved note");
        pdf_delete_annot(ctx, page, second);
        pdf_end_operation(ctx, doc);
        pdf_update_page(ctx, page);
        auto changed = CaptureRecoveryState(ctx, doc);
        snprintf(path, sizeof(path), "%s/changed.pdf", dir);
        pdf_save_snapshot(ctx, doc, path);
        RequireStateUnchanged(ctx, doc, changed);
        RequireRecovery(ctx, CheckSnapshot(ctx, path, "changed unsaved note", nullptr, password),
                        "change/delete snapshot contents wrong");
        pdf_write_options opts = pdf_default_write_options;
        opts.do_incremental = 1;
        snprintf(path, sizeof(path), "%s/final.pdf", dir);
        pdf_save_document(ctx, doc, path, &opts);
        RequireRecovery(ctx, CheckSnapshot(ctx, path, "changed unsaved note", nullptr, password),
                        "normal save after recovery checkpoints lost edits");
        fprintf(stderr, "PASS: repeat, output failures, undo/redo, change/delete, normal save\n");
        ok = true;
    }
    fz_always(ctx) {
        pdf_drop_annot(ctx, b);
        pdf_drop_annot(ctx, a);
        fz_drop_page(ctx, (fz_page*)page);
        pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) {
        fprintf(stderr, "ExtendedSnapshotProbe: %s\n", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
    return ok ? 0 : 1;
}

static int MakeSnapshotFixture(const char* path, const char* kind) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) return 1;
    pdf_document* doc = nullptr;
    pdf_obj* resources = nullptr;
    pdf_obj* page = nullptr;
    fz_buffer* contents = nullptr;
    bool ok = false;
    fz_var(doc);
    fz_var(resources);
    fz_var(page);
    fz_var(contents);
    fz_var(ok);
    fz_try(ctx) {
        doc = pdf_create_document(ctx);
        resources = pdf_new_dict(ctx, doc, 0);
        contents = fz_new_buffer(ctx, 1);
        page = pdf_add_page(ctx, doc, {0, 0, 300, 300}, 0, resources, contents);
        pdf_insert_page(ctx, doc, 0, page);
        pdf_write_options opts = pdf_default_write_options;
        if (strcmp(kind, "xref-stream") == 0) {
            opts.do_use_objstms = 1;
        } else if (strcmp(kind, "encrypted") == 0) {
            opts.do_encrypt = PDF_ENCRYPT_AES_256;
            memcpy(opts.opwd_utf8, "owner-test-only", sizeof("owner-test-only"));
            memcpy(opts.upwd_utf8, "reader-test-only", sizeof("reader-test-only"));
        } else {
            RequireRecovery(ctx, strcmp(kind, "table") == 0, "unknown fixture kind");
        }
        pdf_save_document(ctx, doc, path, &opts);
        RequireRecovery(ctx, doc->last_xref_was_old_style == (strcmp(kind, "xref-stream") != 0),
                        "fixture xref style mismatch");
        ok = true;
    }
    fz_always(ctx) {
        pdf_drop_obj(ctx, page);
        pdf_drop_obj(ctx, resources);
        fz_drop_buffer(ctx, contents);
        pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) {
        fprintf(stderr, "MakeSnapshotFixture: %s\n", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
    return ok ? 0 : 1;
}

// Wait after the snapshot is complete. The test controller kills this disposable
// process and opens the checkpoint in a separate process, without normal cleanup.
static int SnapshotCrashFixture(const char* original, const char* dest, const char* password) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) return 1;
    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    pdf_annot* annot = nullptr;
    fz_var(doc);
    fz_var(page);
    fz_var(annot);
    fz_try(ctx) {
        doc = pdf_open_document(ctx, original);
        if (password && !pdf_authenticate_password(ctx, doc, password))
            fz_throw(ctx, FZ_ERROR_GENERIC, "fixture password invalid");
        pdf_enable_journal(ctx, doc);
        page = pdf_load_page(ctx, doc, 0);
        pdf_begin_operation(ctx, doc, "crash fixture edit");
        annot = pdf_create_annot(ctx, page, PDF_ANNOT_TEXT);
        pdf_set_annot_contents(ctx, annot, "note before termination");
        pdf_set_annot_rect(ctx, annot, {20, 20, 50, 50});
        pdf_end_operation(ctx, doc);
        pdf_update_page(ctx, page);
        auto state = CaptureRecoveryState(ctx, doc);
        pdf_save_snapshot(ctx, doc, dest);
        RequireStateUnchanged(ctx, doc, state);
        printf("READY\n");
        fflush(stdout);
        // Keep stdin open from the parent until external process termination.
        getchar();
    }
    fz_always(ctx) {
        pdf_drop_annot(ctx, annot);
        fz_drop_page(ctx, (fz_page*)page);
        pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) {
        fprintf(stderr, "SnapshotCrashFixture: %s\n", fz_caught_message(ctx));
    }
    fz_drop_context(ctx);
    // A normal exit is not a successful crash test.
    return 1;
}
static int CheckCrashSnapshot(const char* path, const char* password) {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) return 1;
    bool ok = CheckSnapshot(ctx, path, "note before termination", nullptr, password);
    fz_drop_context(ctx);
    return ok ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc == 4 && strcmp(argv[1], "-snapshot-fixture") == 0) return MakeSnapshotFixture(argv[2], argv[3]);
    if ((argc == 4 || argc == 5) && strcmp(argv[1], "-snapshot-crash") == 0)
        return SnapshotCrashFixture(argv[2], argv[3], argc == 5 ? argv[4] : nullptr);
    if ((argc == 3 || argc == 4) && strcmp(argv[1], "-snapshot-check") == 0)
        return CheckCrashSnapshot(argv[2], argc == 4 ? argv[3] : nullptr);
    if ((argc == 4 || argc == 5) && strcmp(argv[1], "-snapshot-extended") == 0)
        return ExtendedSnapshotProbe(argv[2], argv[3], argc == 5 ? argv[4] : nullptr);
    if (argc == 3 && strcmp(argv[1], "-js-throw") == 0) {
        return JsFaultTest(argv[2], JsFault::ConsoleThrows);
    }
    if (argc == 3 && strcmp(argv[1], "-js-oom") == 0) {
        return JsFaultTest(argv[2], JsFault::ValueCopyOom);
    }
    if (argc != 2) {
        fprintf(stderr, "usage: test_mupdf [-js-throw | -js-oom] <file>\n");
        return 2;
    }
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) {
        fprintf(stderr, "fz_new_context() failed\n");
        return 1;
    }
    fz_document* doc = nullptr;
    int nPages = 0;
    fz_var(doc);
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        doc = fz_open_document(ctx, argv[1]);
        nPages = fz_count_pages(ctx, doc);
    }
    fz_always(ctx) {
        fz_drop_document(ctx, doc);
    }
    fz_catch(ctx) {
        fprintf(stderr, "%s: %s\n", argv[1], fz_caught_message(ctx));
        fz_drop_context(ctx);
        return 1;
    }
    printf("%s: %d pages\n", argv[1], nPages);
    fz_drop_context(ctx);
    return 0;
}
