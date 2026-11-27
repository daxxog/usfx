// fuzz_compile.c — libFuzzer target for usfx_compile.
//
// Capacities are derived from the input size instead of being generous
// constants: the compiler's job is to fail precisely when a caller buffer is
// too small, so the fuzzer must exercise both success and every overflow path.
// The multipliers come from the full WEB fixture measurements: ~0.16 records
// per input byte, ~1.6 pool bytes per input byte, and far fewer than one index
// entry per 64 bytes. The constants below are that sketch with headroom.
//
// Build: zig build fuzz
// Run:   zig-out/bin/fuzz_compile cache/fuzz_corpus -max_total_time=60
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (data == NULL || size == 0) {
        return 0;
    }
    if (size > (size_t)(1024 * 1024)) {
        return 0;
    }
    uint32_t input_bytes = (uint32_t)size;
    uint32_t records_capacity = input_bytes + 16;
    uint32_t pool_capacity_bytes = input_bytes * 2 + 64;
    uint32_t books_capacity = input_bytes / 64 + 8;
    uint32_t chapters_capacity = input_bytes / 64 + 8;
    uint32_t verses_capacity = input_bytes / 32 + 8;

    usfx_record *records = malloc((size_t)records_capacity * sizeof(usfx_record));
    char *pool = malloc((size_t)pool_capacity_bytes);
    usfx_book_entry *books = malloc((size_t)books_capacity * sizeof(usfx_book_entry));
    usfx_chapter_entry *chapters = malloc((size_t)chapters_capacity
        * sizeof(usfx_chapter_entry));
    usfx_verse_entry *verses = malloc((size_t)verses_capacity * sizeof(usfx_verse_entry));
    if (records == NULL || pool == NULL || books == NULL || chapters == NULL
        || verses == NULL) {
        free(records);
        free(pool);
        free(books);
        free(chapters);
        free(verses);
        return 0;
    }

    usfx_compile_buffers buffers;
    buffers.records = records;
    buffers.records_capacity = records_capacity;
    buffers.pool = pool;
    buffers.pool_capacity_bytes = pool_capacity_bytes;
    buffers.books = books;
    buffers.books_capacity = books_capacity;
    buffers.chapters = chapters;
    buffers.chapters_capacity = chapters_capacity;
    buffers.verses = verses;
    buffers.verses_capacity = verses_capacity;

    usfx_doc doc;
    usfx_diag diag;
    memset(&doc, 0, sizeof(doc));
    memset(&diag, 0, sizeof(diag));
    (void)usfx_compile((const char *)data, input_bytes, &buffers, &doc, &diag);

    free(records);
    free(pool);
    free(books);
    free(chapters);
    free(verses);
    return 0;
}
