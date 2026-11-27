// test_lexicon.c — synthetic and real-blob tests for the offline lexicon.
//
// The synthetic image fixes the header and table contract without depending on
// cache/. The real-blob test is skip-aware because cache/ is gitignored; when
// present it checks the actual Strong's/BDB gaps and all-empty Greek scholarly
// table produced by scripts/build_lexicon.zig.
//
// SPDX-License-Identifier: MIT

#include "lexicon.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t failure_count = 0;
static uint32_t test_count = 0;
static uint32_t skip_count = 0;

static void fail(const char *file, int line, const char *condition)
{
    fprintf(stderr, "FAIL %s:%d: %s\n", file, line, condition);
    failure_count += 1;
}

#define ASSERT(condition) \
    do { \
        if (!(condition)) { \
            fail(__FILE__, __LINE__, #condition); \
            return; \
        } \
    } while (0)

#define ASSERT_EQ(expected, actual) \
    do { \
        uint64_t expected_value_ = (uint64_t)(expected); \
        uint64_t actual_value_ = (uint64_t)(actual); \
        if (expected_value_ != actual_value_) { \
            fprintf(stderr, "FAIL %s:%d: expected %llu, got %llu (%s == %s)\n", \
                __FILE__, __LINE__, (unsigned long long)expected_value_, \
                (unsigned long long)actual_value_, #expected, #actual); \
            failure_count += 1; \
            return; \
        } \
    } while (0)

#define SKIP(reason) \
    do { \
        fprintf(stderr, "SKIP %s:%d: %s\n", __FILE__, __LINE__, (reason)); \
        skip_count += 1; \
        return; \
    } while (0)

static void run_all_tests(void);

int usfx_test_main(void)
{
    run_all_tests();
    printf("%u tests, %u failures, %u skipped\n", test_count, failure_count,
        skip_count);
    if (failure_count > 255) {
        failure_count = 255;
    }
    return (int)failure_count;
}

static uint32_t read_u32(const uint8_t *bytes, uint32_t offset)
{
    assert(bytes != NULL);
    return (uint32_t)bytes[offset]
        | ((uint32_t)bytes[offset + 1] << 8)
        | ((uint32_t)bytes[offset + 2] << 16)
        | ((uint32_t)bytes[offset + 3] << 24);
}

static void put_u32(uint8_t *bytes, uint32_t offset, uint32_t value)
{
    assert(bytes != NULL);
    bytes[offset] = (uint8_t)value;
    bytes[offset + 1] = (uint8_t)(value >> 8);
    bytes[offset + 2] = (uint8_t)(value >> 16);
    bytes[offset + 3] = (uint8_t)(value >> 24);
}

static void put_span(uint8_t *blob, uint32_t table_offset, uint32_t index,
    uint32_t offset, uint32_t length)
{
    assert(blob != NULL);
    put_u32(blob, table_offset + index * 8, offset);
    put_u32(blob, table_offset + index * 8 + 4, length);
}

static uint8_t *make_synthetic_blob(uint32_t *length_out)
{
    assert(length_out != NULL);
    const uint32_t table_bytes = (USFX_LEXICON_HEBREW_COUNT * 2
        + USFX_LEXICON_GREEK_COUNT * 2) * 8;
    const uint32_t pool_offset = (uint32_t)sizeof(usfx_lexicon_header)
        + table_bytes;
    const char text[] = "primary father/BDB father";
    const uint32_t pool_length = (uint32_t)sizeof(text) - 1;
    const uint32_t length = pool_offset + pool_length;
    uint8_t *blob = calloc(1, length);
    if (blob == NULL) {
        return NULL;
    }
    memcpy(blob, USFX_LEXICON_MAGIC, USFX_LEXICON_MAGIC_BYTES);
    put_u32(blob, 8, USFX_LEXICON_VERSION);
    put_u32(blob, 12, (uint32_t)sizeof(usfx_lexicon_header));
    put_u32(blob, 16, length);
    put_u32(blob, 20, pool_offset);
    put_u32(blob, 24, pool_length);
    put_u32(blob, 28, USFX_LEXICON_TABLE_COUNT);
    put_u32(blob, 36, USFX_LEXICON_HEBREW_BASE);
    put_u32(blob, 40, USFX_LEXICON_HEBREW_COUNT);
    put_u32(blob, 44, (uint32_t)sizeof(usfx_lexicon_header));
    put_u32(blob, 48, USFX_LEXICON_GREEK_BASE);
    put_u32(blob, 52, USFX_LEXICON_GREEK_COUNT);
    put_u32(blob, 56, (uint32_t)sizeof(usfx_lexicon_header)
        + USFX_LEXICON_HEBREW_COUNT * 8);
    put_u32(blob, 60, USFX_LEXICON_HEBREW_BASE);
    put_u32(blob, 64, USFX_LEXICON_HEBREW_COUNT);
    put_u32(blob, 68, (uint32_t)sizeof(usfx_lexicon_header)
        + USFX_LEXICON_HEBREW_COUNT * 8
        + USFX_LEXICON_GREEK_COUNT * 8);
    put_u32(blob, 72, USFX_LEXICON_GREEK_BASE);
    put_u32(blob, 76, USFX_LEXICON_GREEK_COUNT);
    put_u32(blob, 80, (uint32_t)sizeof(usfx_lexicon_header)
        + USFX_LEXICON_HEBREW_COUNT * 8
        + USFX_LEXICON_GREEK_COUNT * 8
        + USFX_LEXICON_HEBREW_COUNT * 8);
    const uint32_t primary_hebrew = (uint32_t)sizeof(usfx_lexicon_header);
    const uint32_t primary_greek = primary_hebrew + USFX_LEXICON_HEBREW_COUNT * 8;
    const uint32_t scholarly_hebrew = primary_greek + USFX_LEXICON_GREEK_COUNT * 8;
    put_span(blob, primary_hebrew, 225, 0, 7);
    put_span(blob, primary_greek, 25, 8, 6);
    put_span(blob, scholarly_hebrew, 225, 15, 10);
    memcpy(blob + pool_offset, text, pool_length);
    *length_out = length;
    return blob;
}

static void test_synthetic_lookup(void)
{
    uint32_t length = 0;
    uint8_t *blob = make_synthetic_blob(&length);
    ASSERT(blob != NULL);
    usfx_lexicon_view view;
    ASSERT(usfx_lexicon_blob_validate(blob, length, &view));
    usfx_lexicon_result result;
    ASSERT_EQ(1u, usfx_lexicon_entry(&view, "H226", 4, &result));
    ASSERT_EQ(0u, result.primary.offset_bytes);
    ASSERT_EQ(7u, result.primary.length_bytes);
    ASSERT_EQ(15u, result.scholarly.offset_bytes);
    ASSERT_EQ(10u, result.scholarly.length_bytes);
    ASSERT_EQ(1u, usfx_lexicon_entry(&view, "G26", 3, &result));
    ASSERT_EQ(8u, result.primary.offset_bytes);
    ASSERT_EQ(6u, result.primary.length_bytes);
    ASSERT_EQ(0u, result.scholarly.length_bytes);
    ASSERT_EQ(0u, usfx_lexicon_entry(&view, "H1", 2, &result));
    ASSERT_EQ(0u, result.primary.length_bytes);
    ASSERT_EQ(0u, result.scholarly.length_bytes);
    ASSERT_EQ(0u, usfx_lexicon_entry(&view, "H226A", 5, &result));
    ASSERT_EQ(0u, usfx_lexicon_entry(&view, "h226", 4, &result));
    ASSERT_EQ(0u, usfx_lexicon_entry(&view, "H0", 2, &result));
    ASSERT_EQ(0u, usfx_lexicon_entry(&view, "H8675", 5, &result));
    ASSERT_EQ(0u, usfx_lexicon_entry(&view, "G5625", 5, &result));
    free(blob);
}

static void test_synthetic_rejections(void)
{
    uint32_t length = 0;
    uint8_t *blob = make_synthetic_blob(&length);
    ASSERT(blob != NULL);
    usfx_lexicon_view view;

    uint8_t *copy = malloc(length);
    ASSERT(copy != NULL);
    memcpy(copy, blob, length);
    copy[0] = 'X';
    ASSERT(!usfx_lexicon_blob_validate(copy, length, &view));
    memcpy(copy, blob, length);
    ASSERT(!usfx_lexicon_blob_validate(copy, length - 1, &view));
    memcpy(copy, blob, length);
    put_u32(copy, 16, length - 1);
    ASSERT(!usfx_lexicon_blob_validate(copy, length, &view));
    memcpy(copy, blob, length);
    put_u32(copy, 44, (uint32_t)sizeof(usfx_lexicon_header) + 1);
    ASSERT(!usfx_lexicon_blob_validate(copy, length, &view));
    memcpy(copy, blob, length);
    put_span(copy, (uint32_t)sizeof(usfx_lexicon_header), 0,
        read_u32(blob, 24) + 1, 1);
    ASSERT(!usfx_lexicon_blob_validate(copy, length, &view));
    memcpy(copy, blob, length);
    put_u32(copy, 20, read_u32(blob, 20) - 1);
    ASSERT(!usfx_lexicon_blob_validate(copy, length, &view));

    // Grow the image by one byte, then shift the pool by one. All bounds still
    // hold, so only the header's 4-byte alignment promise can fail validation.
    uint8_t *shifted = malloc(length + 1);
    ASSERT(shifted != NULL);
    memcpy(shifted, blob, length);
    memset(shifted + length, 0, 1);
    put_u32(shifted, 16, length + 1);
    ASSERT(usfx_lexicon_blob_validate(shifted, length + 1, &view));
    put_u32(shifted, 20, read_u32(blob, 20) + 1);
    ASSERT(!usfx_lexicon_blob_validate(shifted, length + 1, &view));

    free(shifted);
    free(copy);
    free(blob);
}

static uint8_t *read_file(const char *path, uint32_t *length_out)
{
    assert(path != NULL);
    assert(length_out != NULL);
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    long length = ftell(file);
    if (length <= 0 || (uint64_t)length > UINT32_MAX) {
        fclose(file);
        return NULL;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    uint8_t *bytes = malloc((size_t)length);
    if (bytes == NULL) {
        fclose(file);
        return NULL;
    }
    if (fread(bytes, 1, (size_t)length, file) != (size_t)length) {
        free(bytes);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *length_out = (uint32_t)length;
    return bytes;
}

static void test_real_blob(void)
{
    uint32_t length = 0;
    uint8_t *blob = read_file("cache/lexicon/lexicon.bin", &length);
    if (blob == NULL) {
        SKIP("cache/lexicon/lexicon.bin is not present");
    }
    usfx_lexicon_view view;
    ASSERT(usfx_lexicon_blob_validate(blob, length, &view));
    usfx_lexicon_result result;
    ASSERT_EQ(1u, usfx_lexicon_entry(&view, "H226", 4, &result));
    ASSERT(result.primary.length_bytes > 0);
    ASSERT_EQ(1u, usfx_lexicon_entry(&view, "G26", 3, &result));
    ASSERT(result.primary.length_bytes > 0);
    ASSERT_EQ(1u, usfx_lexicon_entry(&view, "H226", 4, &result));
    ASSERT(result.scholarly.length_bytes > 0);
    ASSERT_EQ(1u, usfx_lexicon_entry(&view, "H1", 2, &result));
    ASSERT(result.scholarly.length_bytes > 0);
    ASSERT_EQ(1u, usfx_lexicon_entry(&view, "H8674", 5, &result));
    ASSERT(result.scholarly.length_bytes > 0);
    for (uint32_t number = 1; number <= USFX_LEXICON_GREEK_COUNT; number += 1) {
        char code[16];
        int written = snprintf(code, sizeof(code), "G%u", number);
        ASSERT(written > 0 && (uint32_t)written < sizeof(code));
        uint32_t found = usfx_lexicon_entry(&view, code, (uint32_t)written,
            &result);
        ASSERT(found == 1 || (found == 0 && result.primary.length_bytes == 0));
        ASSERT_EQ(0u, result.scholarly.length_bytes);
    }

    FILE *differences = fopen("cache/lexicon/differences.txt", "r");
    if (differences == NULL) {
        free(blob);
        SKIP("cache/lexicon/differences.txt is not present");
    }
    char line[128];
    uint32_t gaps = 0;
    while (fgets(line, sizeof(line), differences) != NULL) {
        unsigned number = 0;
        if (sscanf(line, "greek-primary-missing %u", &number) == 1) {
            char code[16];
            int written = snprintf(code, sizeof(code), "G%u", number);
            ASSERT(written > 0 && (uint32_t)written < sizeof(code));
            ASSERT_EQ(0u, usfx_lexicon_entry(&view, code, (uint32_t)written,
                &result));
            gaps += 1;
        }
    }
    fclose(differences);
    ASSERT_EQ(135u, gaps);

    uint8_t *copy = malloc(length);
    ASSERT(copy != NULL);
    memcpy(copy, blob, length);
    copy[0] = 'X';
    ASSERT(!usfx_lexicon_blob_validate(copy, length, &view));
    memcpy(copy, blob, length);
    ASSERT(!usfx_lexicon_blob_validate(copy, length - 1, &view));
    free(copy);
    free(blob);
}

typedef void (*test_function)(void);

static const test_function tests[] = {
    test_synthetic_lookup,
    test_synthetic_rejections,
    test_real_blob,
};

static void run_all_tests(void)
{
    test_count = (uint32_t)(sizeof(tests) / sizeof(tests[0]));
    for (uint32_t index = 0; index < test_count; index += 1) {
        tests[index]();
    }
}
