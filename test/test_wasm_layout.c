// test_wasm_layout.c — compile-time and native checks for the M4 four-slot arena.
//
// wasm_main.c is intentionally not linked into this suite; this file only
// includes the constants and the public structs, so the native build proves
// the layout contract without pulling freestanding code into the library.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"
#include "usfx_wasm.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

static uint32_t failure_count = 0;
static uint32_t test_count = 0;

static void fail(const char *file, int line, const char *condition)
{
    fprintf(stderr, "FAIL %s:%d: %s\n", file, line, condition);
    failure_count += 1;
}

#define ASSERT(condition)                    \
    do {                                     \
        if (!(condition)) {                  \
            fail(__FILE__, __LINE__, #condition); \
            return;                          \
        }                                    \
    } while (0)

#define ASSERT_EQ(expected, actual)                       \
    do {                                                  \
        uint64_t expected_value_ = (uint64_t)(expected);  \
        uint64_t actual_value_ = (uint64_t)(actual);      \
        if (expected_value_ != actual_value_) {           \
            fprintf(stderr,                               \
                "FAIL %s:%d: expected %llu, got %llu (%s == %s)\n", \
                __FILE__, __LINE__,                       \
                (unsigned long long)expected_value_,      \
                (unsigned long long)actual_value_,        \
                #expected, #actual);                      \
            failure_count += 1;                           \
            return;                                       \
        }                                                 \
    } while (0)

static void run_all_tests(void);

int usfx_test_main(void)
{
    run_all_tests();
    printf("%u tests, %u failures\n", test_count, failure_count);
    if (failure_count > 255) {
        failure_count = 255;
    }
    return (int)failure_count;
}

// Each slot is one contiguous set of regions; the byte counts here must match
// the frozen struct sizes asserted in wasm_main.c. Input is shared by all four
// slots and is counted once, ahead of the slots, in the arena total.
static uint64_t slot0_bytes(void)
{
    return (uint64_t)USFX_WASM_RECORDS_MAX * sizeof(usfx_record)
        + USFX_WASM_POOL_BYTES_MAX
        + (uint64_t)USFX_WASM_BOOKS_MAX * sizeof(usfx_book_entry)
        + (uint64_t)USFX_WASM_CHAPTERS_MAX * sizeof(usfx_chapter_entry)
        + (uint64_t)USFX_WASM_VERSES_MAX * sizeof(usfx_verse_entry)
        + USFX_WASM_HTML_BYTES_MAX;
}

static uint64_t slot1_bytes(void)
{
    return (uint64_t)USFX_WASM_SLOT1_RECORDS_MAX * sizeof(usfx_record)
        + USFX_WASM_SLOT1_POOL_BYTES_MAX
        + (uint64_t)USFX_WASM_SLOT1_BOOKS_MAX * sizeof(usfx_book_entry)
        + (uint64_t)USFX_WASM_SLOT1_CHAPTERS_MAX * sizeof(usfx_chapter_entry)
        + (uint64_t)USFX_WASM_SLOT1_VERSES_MAX * sizeof(usfx_verse_entry)
        + USFX_WASM_HTML_BYTES_MAX;
}

static uint64_t slot3_bytes(void)
{
    return (uint64_t)USFX_WASM_SLOT3_RECORDS_MAX * sizeof(usfx_record)
        + USFX_WASM_SLOT3_POOL_BYTES_MAX
        + (uint64_t)USFX_WASM_SLOT3_BOOKS_MAX * sizeof(usfx_book_entry)
        + (uint64_t)USFX_WASM_SLOT3_CHAPTERS_MAX * sizeof(usfx_chapter_entry)
        + (uint64_t)USFX_WASM_SLOT3_VERSES_MAX * sizeof(usfx_verse_entry)
        + USFX_WASM_HTML_BYTES_MAX;
}

static void test_wasm_arena_constants(void)
{
    uint64_t arena_bytes = slot0_bytes() + slot1_bytes() + slot0_bytes()
        + slot3_bytes() + USFX_WASM_LEXICON_BYTES_MAX
        + USFX_WASM_INPUT_BYTES_MAX;

    ASSERT_EQ(280550912u, USFX_WASM_ARENA_BYTES);
    ASSERT_EQ((uint32_t)USFX_WASM_ARENA_BYTES, (uint32_t)arena_bytes);
    ASSERT_EQ(8u, (uint32_t)sizeof(usfx_record));
    ASSERT_EQ(28u, (uint32_t)sizeof(usfx_book_entry));
    ASSERT_EQ(28u, (uint32_t)sizeof(usfx_chapter_entry));
    ASSERT_EQ(16u, (uint32_t)sizeof(usfx_verse_entry));
    ASSERT(USFX_WASM_ARENA_BYTES <= USFX_WASM_MEMORY_BYTES);
    ASSERT(USFX_WASM_MEMORY_BYTES - USFX_WASM_ARENA_BYTES
        >= USFX_WASM_STACK_BYTES + USFX_WASM_STATIC_BYTES_MAX);
    ASSERT_EQ(1u, USFX_WASM_ABI_VERSION);
    ASSERT_EQ(4u, USFX_WASM_SLOT_COUNT);
    ASSERT(USFX_WASM_STATUS_BAD_INDEX > (uint32_t)USFX_ERR_SEARCH_VERSE_OVERFLOW);
}

static void test_wasm_arena_fits_measured_fixtures(void)
{
    // Slot 0 is measured on eng-webbe/eng-web (docs/m4_wasm.md).
    ASSERT(USFX_WASM_INPUT_BYTES_MAX >= 19014106u);
    ASSERT(USFX_WASM_RECORDS_MAX >= 3079141u);
    ASSERT(USFX_WASM_POOL_BYTES_MAX >= 29870996u);
    ASSERT(USFX_WASM_BOOKS_MAX >= 83u);
    ASSERT(USFX_WASM_CHAPTERS_MAX >= 1405u);
    ASSERT(USFX_WASM_VERSES_MAX >= 38058u);
    // Slot 1 is measured on grcsbl: 5,067,419 input / 649,225 records /
    // ~7.17 MB pool / 32 books / 265 chapters / 7,939 verses. Every document
    // uploads through the one shared input buffer.
    ASSERT(USFX_WASM_INPUT_BYTES_MAX >= 5067419u);
    ASSERT(USFX_WASM_SLOT1_RECORDS_MAX >= 649225u);
    ASSERT(USFX_WASM_SLOT1_POOL_BYTES_MAX >= 7517000u);
    ASSERT(USFX_WASM_SLOT1_BOOKS_MAX >= 32u);
    ASSERT(USFX_WASM_SLOT1_CHAPTERS_MAX >= 265u);
    ASSERT(USFX_WASM_SLOT1_VERSES_MAX >= 7939u);
    // The generous caps leave at least a doubling for the indexed structures.
    ASSERT(USFX_WASM_SLOT1_RECORDS_MAX >= 2u * 649225u);
    ASSERT(USFX_WASM_SLOT1_POOL_BYTES_MAX >= 2u * 7517000u);
    ASSERT(USFX_WASM_SLOT1_BOOKS_MAX >= 2u * 32u);
    ASSERT(USFX_WASM_SLOT1_VERSES_MAX >= 2u * 7939u);
    // Slot 2 is measured on eng-kjv2006: 12,180,470 input bytes / 66 books,
    // all of which fit the slot 0 full-Bible caps unchanged.
    ASSERT(USFX_WASM_INPUT_BYTES_MAX >= 12180470u);
    ASSERT(USFX_WASM_BOOKS_MAX >= 66u);
    // Slot 3 is measured on hboMT: 11,509,359 input / 1,388,312 records /
    // 16,073,744 pool / 39 books / 929 chapters / 23,261 verses.
    ASSERT(USFX_WASM_INPUT_BYTES_MAX >= 2u * 11509359u);
    ASSERT(USFX_WASM_SLOT3_RECORDS_MAX >= 2u * 1388312u);
    ASSERT(USFX_WASM_SLOT3_POOL_BYTES_MAX >= 2u * 16073744u);
    ASSERT(USFX_WASM_SLOT3_BOOKS_MAX >= 39u);
    ASSERT(USFX_WASM_SLOT3_CHAPTERS_MAX >= 2u * 929u);
    ASSERT(USFX_WASM_SLOT3_VERSES_MAX >= 2u * 23261u);
    ASSERT(USFX_WASM_HTML_BYTES_MAX >= 110106u);
    ASSERT(USFX_WASM_HTML_BYTES_MAX >= (128u * 1024u));
    ASSERT_EQ(25165824u, USFX_WASM_INPUT_BYTES_MAX);
    ASSERT_EQ(8u * 1024u * 1024u, USFX_WASM_LEXICON_BYTES_MAX);
    ASSERT_EQ(280u * 1024u * 1024u, USFX_WASM_MEMORY_BYTES);
    ASSERT_EQ(293601280u, USFX_WASM_MEMORY_BYTES);
    ASSERT_EQ(256u, USFX_WASM_POPUP_SCRATCH_BYTES_MAX);
    ASSERT_EQ(280550912u, USFX_WASM_ARENA_BYTES);
}

static void test_wasm_slots_are_disjoint(void)
{
    // Frozen sizes and the region sum are two independent statements of the
    // same layout: a padding change or a drifted cap fails one of them.
    ASSERT_EQ(77716480u, (uint32_t)slot0_bytes());
    ASSERT_EQ(30686976u, (uint32_t)slot1_bytes());
    ASSERT_EQ(60876544u, (uint32_t)slot3_bytes());
    uint64_t arena_bytes = slot0_bytes() + slot1_bytes() + slot0_bytes()
        + slot3_bytes() + USFX_WASM_LEXICON_BYTES_MAX
        + USFX_WASM_INPUT_BYTES_MAX;
    ASSERT_EQ((uint32_t)arena_bytes, USFX_WASM_ARENA_BYTES);
    ASSERT(USFX_WASM_ARENA_BYTES < USFX_WASM_MEMORY_BYTES);
    ASSERT(USFX_WASM_MEMORY_BYTES - USFX_WASM_ARENA_BYTES >= 5u * 1024u * 1024u);
    ASSERT(USFX_WASM_SLOT0 == 0u);
    ASSERT(USFX_WASM_SLOT1 == 1u);
    ASSERT(USFX_WASM_SLOT2 == 2u);
    ASSERT(USFX_WASM_SLOT3 == 3u);
}

static void test_wasm_regions_are_aligned(void)
{
    ASSERT_EQ(0u, USFX_WASM_INPUT_BYTES_MAX % 8u);
    ASSERT_EQ(0u, USFX_WASM_POOL_BYTES_MAX % 8u);
    ASSERT_EQ(0u, USFX_WASM_SLOT1_POOL_BYTES_MAX % 8u);
    ASSERT_EQ(0u, USFX_WASM_SLOT3_POOL_BYTES_MAX % 8u);
    ASSERT_EQ(0u, ((uint32_t)USFX_WASM_RECORDS_MAX * 8u) % 8u);
    ASSERT_EQ(0u, ((uint32_t)USFX_WASM_SLOT1_RECORDS_MAX * 8u) % 8u);
    ASSERT_EQ(0u, USFX_WASM_HTML_BYTES_MAX % 4u);
    ASSERT_EQ(0u, USFX_WASM_LEXICON_BYTES_MAX % 4u);
    ASSERT_EQ(0u, USFX_WASM_MEMORY_BYTES % 65536u);
    ASSERT(USFX_WASM_MEMORY_BYTES - USFX_WASM_ARENA_BYTES >= 5u * 1024u * 1024u);
}

static void test_wasm_search_regions(void)
{
    uint64_t hit_bytes = (uint64_t)USFX_WASM_SEARCH_HITS_MAX
        * sizeof(usfx_search_hit);
    ASSERT_EQ((uint32_t)USFX_WASM_SEARCH_HITS_BYTES, (uint32_t)hit_bytes);
    ASSERT_EQ(USFX_WASM_SEARCH_QUERY_BYTES_MAX, USFX_SEARCH_QUERY_BYTES_MAX);
    ASSERT(USFX_WASM_SEARCH_QUERY_BYTES_MAX <= USFX_WASM_STATIC_BYTES_MAX);
    ASSERT(USFX_WASM_SEARCH_HITS_BYTES < USFX_WASM_HTML_BYTES_MAX);
    ASSERT_EQ(USFX_WASM_HTML_BYTES_MAX - USFX_WASM_SEARCH_HITS_BYTES,
        USFX_WASM_HTML_OUTPUT_BYTES_MAX);
    ASSERT(USFX_WASM_HTML_OUTPUT_BYTES_MAX >= 110106u);
    ASSERT(USFX_WASM_HTML_OUTPUT_BYTES_MAX >= (128u * 1024u));
    ASSERT_EQ(0u, USFX_WASM_SEARCH_HITS_BYTES % 4u);
    ASSERT(USFX_WASM_SEARCH_QUERY_BYTES_MAX > 0);
    ASSERT(USFX_SEARCH_HITS_PER_PAGE <= USFX_WASM_SEARCH_HITS_MAX);
}

typedef void (*test_function)(void);

static const test_function tests[] = {
    test_wasm_arena_constants,
    test_wasm_arena_fits_measured_fixtures,
    test_wasm_slots_are_disjoint,
    test_wasm_regions_are_aligned,
    test_wasm_search_regions,
};

static void run_all_tests(void)
{
    test_count = (uint32_t)(sizeof(tests) / sizeof(tests[0]));
    for (uint32_t index = 0; index < test_count; index += 1) {
        tests[index]();
    }
}
