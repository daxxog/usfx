// route.c — the reader hash grammar. JS only writes a hash and executes the
// resulting target; every parse, default, clamp, reference lookup, and search
// fallback decision lives here so it is natively testable.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include "internal.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static char route_fold(char byte)
{
    if (byte >= 'A' && byte <= 'Z') {
        return (char)(byte - 'A' + 'a');
    }
    return byte;
}

static uint32_t route_hex_value(char byte)
{
    if (byte >= '0' && byte <= '9') {
        return (uint32_t)(byte - '0');
    }
    char folded = route_fold(byte);
    if (folded >= 'a' && folded <= 'f') {
        return (uint32_t)(folded - 'a' + 10);
    }
    return UINT32_MAX;
}

// Browser fragments encode spaces as %20. Decode in place, left to right, so
// the read pointer can never pass the write pointer. A malformed escape is
// copied as a literal '%' and the remaining bytes are examined normally.
static uint32_t route_percent_decode(char *bytes, uint32_t length_bytes)
{
    assert(bytes != NULL || length_bytes == 0);
    uint32_t read = 0;
    uint32_t write = 0;
    while (read < length_bytes) {
        assert(read >= write);
        if (bytes[read] == '%' && read + 2 < length_bytes) {
            uint32_t high = route_hex_value(bytes[read + 1]);
            uint32_t low = route_hex_value(bytes[read + 2]);
            if (high != UINT32_MAX && low != UINT32_MAX) {
                bytes[write] = (char)((high << 4) | low);
                write += 1;
                read += 3;
                continue;
            }
        }
        bytes[write] = bytes[read];
        write += 1;
        read += 1;
    }
    assert(write <= length_bytes);
    return write;
}

// View values are deliberately forgiving: bad or overflowing values become 0,
// matching the old URLSearchParams behaviour instead of rejecting the hash.
static uint32_t route_parse_decimal(const char *bytes, uint32_t length_bytes)
{
    assert(bytes != NULL || length_bytes == 0);
    if (length_bytes == 0) {
        return 0;
    }
    uint32_t value = 0;
    for (uint32_t index = 0; index < length_bytes; index += 1) {
        unsigned char byte = (unsigned char)bytes[index];
        if (byte < '0' || byte > '9') {
            return 0;
        }
        uint32_t digit = (uint32_t)(byte - '0');
        if (value > (UINT32_MAX - digit) / 10) {
            return 0;
        }
        value = value * 10 + digit;
    }
    return value;
}

// A trailing @<digits> is a page offset only when the digits are non-empty and
// fit uint32_t. Every other shape fails open: the '@' stays literal query text
// and the offset remains zero, so a typo cannot silently change what is searched.
static void route_strip_offset(char *hash_bytes,
    uint32_t *query_length_bytes, uint32_t *search_offset_out)
{
    assert(hash_bytes != NULL || *query_length_bytes == 0);
    assert(query_length_bytes != NULL);
    assert(search_offset_out != NULL);
    uint32_t end = *query_length_bytes;
    uint32_t digits_start = end;
    while (digits_start > 0 && hash_bytes[digits_start - 1] >= '0'
        && hash_bytes[digits_start - 1] <= '9') {
        digits_start -= 1;
    }
    if (digits_start == end || digits_start == 0
        || hash_bytes[digits_start - 1] != '@') {
        return;
    }
    uint32_t offset = 0;
    for (uint32_t index = digits_start; index < end; index += 1) {
        uint32_t digit = (uint32_t)(hash_bytes[index] - '0');
        if (offset > (UINT32_MAX - digit) / 10) {
            return;
        }
        offset = offset * 10 + digit;
    }
    *query_length_bytes = digits_start - 1;
    *search_offset_out = offset;
}

// All SEARCH exits share this one span setup so the offset rule is applied to
// Strong's-shaped queries and text fallbacks identically.
static usfx_route_kind route_finish_search(char *hash_bytes,
    uint32_t hash_length_bytes, uint32_t *query_offset_bytes,
    uint32_t *query_length_bytes, uint32_t *search_offset_out)
{
    assert(hash_bytes != NULL || hash_length_bytes == 0);
    assert(query_offset_bytes != NULL);
    assert(query_length_bytes != NULL);
    assert(search_offset_out != NULL);
    *query_offset_bytes = 0;
    *query_length_bytes = hash_length_bytes;
    route_strip_offset(hash_bytes, query_length_bytes, search_offset_out);
    return USFX_ROUTE_SEARCH;
}

static void route_parse_view(const char *hash_bytes, uint32_t hash_length_bytes,
    uint32_t *book_out, uint32_t *chapter_out, uint32_t *verse_out,
    bool *has_book_out)
{
    assert(hash_bytes != NULL || hash_length_bytes == 0);
    assert(book_out != NULL);
    assert(chapter_out != NULL);
    assert(verse_out != NULL);
    assert(has_book_out != NULL);
    *book_out = 0;
    *chapter_out = 0;
    *verse_out = 0;
    *has_book_out = false;
    bool has_chapter = false;
    bool has_verse = false;
    uint32_t position = 0;
    while (position < hash_length_bytes) {
        uint32_t end = position;
        while (end < hash_length_bytes && hash_bytes[end] != '&') {
            end += 1;
        }
        uint32_t equals = position;
        while (equals < end && hash_bytes[equals] != '=') {
            equals += 1;
        }
        uint32_t key_length = equals - position;
        uint32_t value_start = equals < end ? equals + 1 : end;
        uint32_t value_length = end - value_start;
        if (key_length == 1) {
            char key = hash_bytes[position];
            if (key == 'b' && !*has_book_out) {
                *has_book_out = true;
                *book_out = route_parse_decimal(hash_bytes + value_start,
                    value_length);
            } else if (key == 'c' && !has_chapter) {
                has_chapter = true;
                *chapter_out = route_parse_decimal(hash_bytes + value_start,
                    value_length);
            } else if (key == 'v' && !has_verse) {
                has_verse = true;
                *verse_out = route_parse_decimal(hash_bytes + value_start,
                    value_length);
            }
        }
        position = end == hash_length_bytes ? end : end + 1;
    }
}

static void route_apply_view(const usfx_doc *doc, uint32_t requested_book,
    uint32_t requested_chapter, uint32_t requested_verse,
    uint32_t *book_out, uint32_t *chapter_out, uint32_t *verse_out)
{
    assert(doc != NULL);
    assert(book_out != NULL);
    assert(chapter_out != NULL);
    assert(verse_out != NULL);
    uint32_t book = requested_book;
    if (doc->book_count == 0 || book >= doc->book_count) {
        book = 0;
    }
    uint32_t chapter = requested_chapter;
    uint32_t chapter_count = doc->book_count == 0
        ? 0 : doc->books[book].chapter_count;
    if (chapter >= chapter_count) {
        chapter = 0;
    }
    uint32_t verse = 0;
    if (chapter_count > 0) {
        const usfx_chapter_entry *entry =
            &doc->chapters[doc->books[book].chapter_first + chapter];
        assert(entry->verse_first + entry->verse_count <= doc->verse_count);
        for (uint32_t index = 0; index < entry->verse_count; index += 1) {
            if (doc->verses[entry->verse_first + index].verse
                == requested_verse) {
                verse = requested_verse;
                break;
            }
        }
    }
    *book_out = book;
    *chapter_out = chapter;
    *verse_out = verse;
}

usfx_route_kind usfx_route(const usfx_doc *doc, char *hash_bytes,
    uint32_t hash_length_bytes, uint32_t *book_index_out,
    uint32_t *chapter_index_out, uint32_t *verse_number_out,
    uint32_t *query_offset_bytes, uint32_t *query_length_bytes,
    uint32_t *search_offset_out)
{
    assert(doc != NULL);
    assert(hash_bytes != NULL || hash_length_bytes == 0);
    assert(book_index_out != NULL);
    assert(chapter_index_out != NULL);
    assert(verse_number_out != NULL);
    assert(query_offset_bytes != NULL);
    assert(query_length_bytes != NULL);
    assert(search_offset_out != NULL);
    *book_index_out = 0;
    *chapter_index_out = 0;
    *verse_number_out = 0;
    *query_offset_bytes = 0;
    *query_length_bytes = 0;
    *search_offset_out = 0;
    if (hash_length_bytes == 0) {
        return USFX_ROUTE_DEFAULT;
    }
    // The caller-provided buffer is decoded in place; JS uses the writable
    // shared scratch and native callers must pass a mutable array.
    hash_length_bytes = route_percent_decode(hash_bytes, hash_length_bytes);
    if (usfx_search_is_strong_shape(hash_bytes, hash_length_bytes)) {
        return route_finish_search(hash_bytes, hash_length_bytes,
            query_offset_bytes, query_length_bytes, search_offset_out);
    }

    uint32_t book = 0;
    uint32_t chapter = 0;
    uint32_t verse = 0;
    bool has_book = false;
    route_parse_view(hash_bytes, hash_length_bytes, &book, &chapter, &verse,
        &has_book);
    if (has_book) {
        route_apply_view(doc, book, chapter, verse, book_index_out,
            chapter_index_out, verse_number_out);
        return USFX_ROUTE_VIEW;
    }

    if (memchr(hash_bytes, '.', hash_length_bytes) != NULL) {
        uint32_t reference_book = 0;
        uint32_t reference_chapter = 0;
        uint32_t reference_verse = 0;
        if (usfx_doc_find_reference(doc, hash_bytes, hash_length_bytes,
                &reference_book, &reference_chapter, &reference_verse)) {
            *book_index_out = reference_book;
            *chapter_index_out = reference_chapter;
            *verse_number_out = reference_verse;
            return USFX_ROUTE_VIEW;
        }
    }
    // Everything else is honest text search, including malformed references.
    // The offset rule belongs to SEARCH only: VIEW and reference hashes return
    // above with their grammar and stored values untouched.
    return route_finish_search(hash_bytes, hash_length_bytes,
        query_offset_bytes, query_length_bytes, search_offset_out);
}
