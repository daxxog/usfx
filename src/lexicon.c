// lexicon.c — validation and direct-index lookup for the offline lexicon blob.
//
// The WASM module copies a complete blob into its dedicated region and calls
// usfx_lexicon_blob_validate once. Every later lookup is a table index and two
// bounds checks; no parsing, allocation, or recursion happens here.
//
// SPDX-License-Identifier: MIT

#include "lexicon.h"

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static bool lexicon_range_ok(uint32_t offset_bytes, uint32_t length_bytes,
    uint32_t limit_bytes)
{
    assert(limit_bytes <= UINT32_MAX);
    uint64_t end = (uint64_t)offset_bytes + (uint64_t)length_bytes;
    return offset_bytes <= limit_bytes && end <= (uint64_t)limit_bytes;
}

static bool lexicon_table_ok(uint32_t offset_bytes, uint32_t count,
    uint32_t header_bytes, uint32_t pool_offset_bytes)
{
    assert(header_bytes <= pool_offset_bytes);
    assert(count > 0);
    uint64_t bytes = (uint64_t)count * sizeof(usfx_lexicon_span);
    if (bytes > UINT32_MAX || (offset_bytes % sizeof(uint32_t)) != 0) {
        return false;
    }
    if (offset_bytes < header_bytes) {
        return false;
    }
    uint64_t end = (uint64_t)offset_bytes + bytes;
    return end <= (uint64_t)pool_offset_bytes;
}

static bool lexicon_spans_ok(const usfx_lexicon_span *spans, uint32_t count,
    uint32_t pool_length_bytes)
{
    assert(spans != NULL);
    assert(count > 0);
    for (uint32_t index = 0; index < count; index += 1) {
        uint32_t offset = spans[index].offset_bytes;
        uint32_t length = spans[index].length_bytes;
        if (length == 0) {
            if (offset != 0) {
                return false;
            }
            continue;
        }
        if (!lexicon_range_ok(offset, length, pool_length_bytes)) {
            return false;
        }
    }
    return true;
}

static bool lexicon_header_ok(const usfx_lexicon_header *header,
    uint32_t blob_length_bytes, uint32_t *pool_offset_out)
{
    assert(header != NULL);
    assert(pool_offset_out != NULL);
    if (memcmp(header->magic, USFX_LEXICON_MAGIC, USFX_LEXICON_MAGIC_BYTES) != 0
        || header->version != USFX_LEXICON_VERSION
        || header->header_bytes != sizeof(usfx_lexicon_header)
        || header->blob_bytes != blob_length_bytes
        || header->table_count != USFX_LEXICON_TABLE_COUNT
        || header->reserved0 != 0) {
        return false;
    }
    // The pool is read as aligned u32-backed records; the header promises that
    // alignment, so an unaligned offset is a malformed image, not a view we can
    // safely hand out.
    if ((header->string_pool_offset_bytes % sizeof(uint32_t)) != 0
        || header->string_pool_offset_bytes < header->header_bytes
        || header->string_pool_offset_bytes > blob_length_bytes
        || !lexicon_range_ok(header->string_pool_offset_bytes,
            header->string_pool_length_bytes, blob_length_bytes)) {
        return false;
    }
    if (header->primary_hebrew_base != USFX_LEXICON_HEBREW_BASE
        || header->primary_hebrew_count != USFX_LEXICON_HEBREW_COUNT
        || header->primary_greek_base != USFX_LEXICON_GREEK_BASE
        || header->primary_greek_count != USFX_LEXICON_GREEK_COUNT
        || header->scholarly_hebrew_base != USFX_LEXICON_HEBREW_BASE
        || header->scholarly_hebrew_count != USFX_LEXICON_HEBREW_COUNT
        || header->scholarly_greek_base != USFX_LEXICON_GREEK_BASE
        || header->scholarly_greek_count != USFX_LEXICON_GREEK_COUNT) {
        return false;
    }
    for (uint32_t index = 0; index < 3; index += 1) {
        if (header->reserved[index] != 0) {
            return false;
        }
    }
    uint32_t header_bytes = header->header_bytes;
    uint32_t pool_offset = header->string_pool_offset_bytes;
    if (!lexicon_table_ok(header->primary_hebrew_offset_bytes,
            header->primary_hebrew_count, header_bytes, pool_offset)
        || !lexicon_table_ok(header->primary_greek_offset_bytes,
            header->primary_greek_count, header_bytes, pool_offset)
        || !lexicon_table_ok(header->scholarly_hebrew_offset_bytes,
            header->scholarly_hebrew_count, header_bytes, pool_offset)
        || !lexicon_table_ok(header->scholarly_greek_offset_bytes,
            header->scholarly_greek_count, header_bytes, pool_offset)) {
        return false;
    }
    // Tables are emitted in order; proving the order also proves non-overlap.
    uint32_t ph_end = header->primary_hebrew_offset_bytes
        + header->primary_hebrew_count * (uint32_t)sizeof(usfx_lexicon_span);
    uint32_t pg_end = header->primary_greek_offset_bytes
        + header->primary_greek_count * (uint32_t)sizeof(usfx_lexicon_span);
    uint32_t sh_end = header->scholarly_hebrew_offset_bytes
        + header->scholarly_hebrew_count * (uint32_t)sizeof(usfx_lexicon_span);
    if (header->primary_hebrew_offset_bytes < header_bytes
        || ph_end > header->primary_greek_offset_bytes
        || pg_end > header->scholarly_hebrew_offset_bytes
        || sh_end > header->scholarly_greek_offset_bytes) {
        return false;
    }
    *pool_offset_out = pool_offset;
    return true;
}

bool usfx_lexicon_blob_validate(const uint8_t *blob_bytes,
    uint32_t blob_length_bytes, usfx_lexicon_view *view_out)
{
    assert(blob_bytes != NULL || blob_length_bytes == 0);
    assert(view_out != NULL);
    *view_out = (usfx_lexicon_view){0};
    if (blob_bytes == NULL || blob_length_bytes < sizeof(usfx_lexicon_header)
        || ((uintptr_t)blob_bytes % _Alignof(usfx_lexicon_header)) != 0) {
        return false;
    }
    const usfx_lexicon_header *header =
        (const usfx_lexicon_header *)(const void *)blob_bytes;
    uint32_t pool_offset = 0;
    if (!lexicon_header_ok(header, blob_length_bytes, &pool_offset)) {
        return false;
    }
    const usfx_lexicon_span *primary_hebrew =
        (const usfx_lexicon_span *)(const void *)(blob_bytes
            + header->primary_hebrew_offset_bytes);
    const usfx_lexicon_span *primary_greek =
        (const usfx_lexicon_span *)(const void *)(blob_bytes
            + header->primary_greek_offset_bytes);
    const usfx_lexicon_span *scholarly_hebrew =
        (const usfx_lexicon_span *)(const void *)(blob_bytes
            + header->scholarly_hebrew_offset_bytes);
    const usfx_lexicon_span *scholarly_greek =
        (const usfx_lexicon_span *)(const void *)(blob_bytes
            + header->scholarly_greek_offset_bytes);
    if (!lexicon_spans_ok(primary_hebrew, header->primary_hebrew_count,
            header->string_pool_length_bytes)
        || !lexicon_spans_ok(primary_greek, header->primary_greek_count,
            header->string_pool_length_bytes)
        || !lexicon_spans_ok(scholarly_hebrew, header->scholarly_hebrew_count,
            header->string_pool_length_bytes)
        || !lexicon_spans_ok(scholarly_greek, header->scholarly_greek_count,
            header->string_pool_length_bytes)) {
        return false;
    }
    view_out->bytes = blob_bytes;
    view_out->length_bytes = blob_length_bytes;
    view_out->header = header;
    view_out->primary_hebrew = primary_hebrew;
    view_out->primary_greek = primary_greek;
    view_out->scholarly_hebrew = scholarly_hebrew;
    view_out->scholarly_greek = scholarly_greek;
    view_out->string_pool = blob_bytes + pool_offset;
    view_out->string_pool_length_bytes = header->string_pool_length_bytes;
    return true;
}

uint32_t usfx_lexicon_entry(const usfx_lexicon_view *view,
    const char *code_bytes, uint32_t code_length_bytes,
    usfx_lexicon_result *result_out)
{
    assert(view != NULL);
    assert(code_bytes != NULL || code_length_bytes == 0);
    assert(result_out != NULL);
    *result_out = (usfx_lexicon_result){0};
    if (view->header == NULL || code_length_bytes < 2
        || (code_bytes[0] != 'H' && code_bytes[0] != 'G')) {
        return 0;
    }
    uint32_t number = 0;
    for (uint32_t index = 1; index < code_length_bytes; index += 1) {
        unsigned char byte = (unsigned char)code_bytes[index];
        if (byte < '0' || byte > '9') {
            return 0;
        }
        uint32_t digit = (uint32_t)(byte - '0');
        if (number > (UINT32_MAX - digit) / 10) {
            return 0;
        }
        number = number * 10 + digit;
    }
    bool greek = code_bytes[0] == 'G';
    const usfx_lexicon_span *primary = greek ? view->primary_greek
                                             : view->primary_hebrew;
    const usfx_lexicon_span *scholarly = greek ? view->scholarly_greek
                                               : view->scholarly_hebrew;
    uint32_t base = greek ? view->header->primary_greek_base
                          : view->header->primary_hebrew_base;
    uint32_t count = greek ? view->header->primary_greek_count
                           : view->header->primary_hebrew_count;
    if (number < base || number - base >= count) {
        return 0;
    }
    uint32_t index = number - base;
    result_out->primary = primary[index];
    result_out->scholarly = scholarly[index];
    return result_out->primary.length_bytes != 0
        || result_out->scholarly.length_bytes != 0 ? 1u : 0u;
}
