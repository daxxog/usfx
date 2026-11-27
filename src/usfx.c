// usfx.c — status strings and entity decoding.
//
// Entity decoding lives here because both the tokenizer (text events) and the
// public usfx_entity_decode (attribute values, comments) must obey exactly the
// same rules. A second implementation inside the parser would be a second
// chance to get numeric references wrong.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include "internal.h"

#include <assert.h>
#include <stddef.h>
#include <string.h>

_Static_assert(USFX_DEPTH_MAX <= UINT32_C(1024), "nesting limit must stay small");
_Static_assert(USFX_ATTRS_MAX <= UINT32_C(64), "attribute limit must stay small");
_Static_assert(USFX_NAME_BYTES_MAX <= UINT32_C(256), "name length limit must stay small");
_Static_assert(USFX_TEXT_BYTES_MAX <= UINT32_C(1024 * 1024), "text run limit must stay small");
_Static_assert(USFX_INPUT_BYTES_MAX <= UINT32_MAX, "input limit must fit uint32_t");
_Static_assert(USFX_ATTRS_MAX >= 8, "must fit the busiest element <w> with eight attributes");

// ---------------------------------------------------------------------------
// Status strings. Keep one line per status, in enum order.
// ---------------------------------------------------------------------------

static const char *const status_strings[] = {
    [USFX_OK] = "USFX_OK",
    [USFX_ERR_INPUT_EMPTY] = "USFX_ERR_INPUT_EMPTY",
    [USFX_ERR_INPUT_TOO_LARGE] = "USFX_ERR_INPUT_TOO_LARGE",
    [USFX_ERR_INPUT_NOT_UTF8] = "USFX_ERR_INPUT_NOT_UTF8",
    [USFX_ERR_BAD_DECL] = "USFX_ERR_BAD_DECL",
    [USFX_ERR_BAD_DOCTYPE] = "USFX_ERR_BAD_DOCTYPE",
    [USFX_ERR_BAD_PI] = "USFX_ERR_BAD_PI",
    [USFX_ERR_BAD_COMMENT] = "USFX_ERR_BAD_COMMENT",
    [USFX_ERR_BAD_CDATA] = "USFX_ERR_BAD_CDATA",
    [USFX_ERR_BAD_TAG] = "USFX_ERR_BAD_TAG",
    [USFX_ERR_UNKNOWN_ELEMENT] = "USFX_ERR_UNKNOWN_ELEMENT",
    [USFX_ERR_UNKNOWN_ATTRIBUTE] = "USFX_ERR_UNKNOWN_ATTRIBUTE",
    [USFX_ERR_BAD_ATTR] = "USFX_ERR_BAD_ATTR",
    [USFX_ERR_ATTR_OVERFLOW] = "USFX_ERR_ATTR_OVERFLOW",
    [USFX_ERR_ATTR_DUPLICATE] = "USFX_ERR_ATTR_DUPLICATE",
    [USFX_ERR_BAD_ENTITY] = "USFX_ERR_BAD_ENTITY",
    [USFX_ERR_ENTITY_RANGE] = "USFX_ERR_ENTITY_RANGE",
    [USFX_ERR_TEXT_OVERFLOW] = "USFX_ERR_TEXT_OVERFLOW",
    [USFX_ERR_DEPTH] = "USFX_ERR_DEPTH",
    [USFX_ERR_NESTING] = "USFX_ERR_NESTING",
    [USFX_ERR_TRUNCATED] = "USFX_ERR_TRUNCATED",
    [USFX_ERR_BAD_TEXT] = "USFX_ERR_BAD_TEXT",
    [USFX_ERR_UNSUPPORTED] = "USFX_ERR_UNSUPPORTED",
    [USFX_ERR_RECORD_OVERFLOW] = "USFX_ERR_RECORD_OVERFLOW",
    [USFX_ERR_POOL_OVERFLOW] = "USFX_ERR_POOL_OVERFLOW",
    [USFX_ERR_BOOK_OVERFLOW] = "USFX_ERR_BOOK_OVERFLOW",
    [USFX_ERR_CHAPTER_OVERFLOW] = "USFX_ERR_CHAPTER_OVERFLOW",
    [USFX_ERR_VERSE_OVERFLOW] = "USFX_ERR_VERSE_OVERFLOW",
    [USFX_ERR_ROOT_ELEMENT] = "USFX_ERR_ROOT_ELEMENT",
    [USFX_ERR_BOOK_CONTEXT] = "USFX_ERR_BOOK_CONTEXT",
    [USFX_ERR_BOOK_CODE] = "USFX_ERR_BOOK_CODE",
    [USFX_ERR_CHAPTER_CONTEXT] = "USFX_ERR_CHAPTER_CONTEXT",
    [USFX_ERR_CHAPTER_NUMBER] = "USFX_ERR_CHAPTER_NUMBER",
    [USFX_ERR_VERSE_CONTEXT] = "USFX_ERR_VERSE_CONTEXT",
    [USFX_ERR_VERSE_NUMBER] = "USFX_ERR_VERSE_NUMBER",
    [USFX_ERR_HTML_OVERFLOW] = "USFX_ERR_HTML_OVERFLOW",
    [USFX_ERR_USFM_OVERFLOW] = "USFX_ERR_USFM_OVERFLOW",
    [USFX_ERR_RENDER_ATTRIBUTE] = "USFX_ERR_RENDER_ATTRIBUTE",
    [USFX_ERR_SEARCH_QUERY_TOO_LONG] = "USFX_ERR_SEARCH_QUERY_TOO_LONG",
    [USFX_ERR_SEARCH_VERSE_OVERFLOW] = "USFX_ERR_SEARCH_VERSE_OVERFLOW",
};

const char *usfx_status_string(uint32_t status)
{
    if (status < sizeof(status_strings) / sizeof(status_strings[0])) {
        return status_strings[status];
    }
    return "USFX_UNKNOWN_STATUS";
}

// ---------------------------------------------------------------------------
// Entity decoding.
// ---------------------------------------------------------------------------

// The value of an ASCII character as a number, or 0xFF when it is not a digit.
// 0xFF compares greater than every radix we use, so callers can validate a
// digit and compute its value in one branch.
static uint32_t digit_value(char byte)
{
    uint32_t value = UINT32_C(0xFF);
    if (byte >= '0' && byte <= '9') {
        value = (uint32_t)(byte - '0');
    } else if (byte >= 'a' && byte <= 'f') {
        value = (uint32_t)(byte - 'a' + 10);
    } else if (byte >= 'A' && byte <= 'F') {
        value = (uint32_t)(byte - 'A' + 10);
    }
    assert(value <= UINT32_C(0x0F) || value == UINT32_C(0xFF));
    return value;
}

// UTF-8 length of a scalar value. Every entity's encoded form is shorter than
// its source spelling ("&#x10FFFF;" is ten bytes for four), which is why the
// public contract can promise decoded_length <= source_length.
static uint32_t utf8_length_bytes(uint32_t code_point)
{
    assert(code_point <= UINT32_C(0x10FFFF));
    assert(sizeof(code_point) == sizeof(uint32_t));
    if (code_point < UINT32_C(0x80)) {
        return 1;
    }
    if (code_point < UINT32_C(0x800)) {
        return 2;
    }
    if (code_point < UINT32_C(0x10000)) {
        return 3;
    }
    return 4;
}

static uint32_t utf8_encode(uint32_t code_point, char *target)
{
    assert(target != NULL);
    assert(code_point <= UINT32_C(0x10FFFF));
    if (code_point < UINT32_C(0x80)) {
        target[0] = (char)code_point;
        return 1;
    }
    if (code_point < UINT32_C(0x800)) {
        target[0] = (char)(UINT32_C(0xC0) | (code_point >> 6));
        target[1] = (char)(UINT32_C(0x80) | (code_point & UINT32_C(0x3F)));
        return 2;
    }
    if (code_point < UINT32_C(0x10000)) {
        target[0] = (char)(UINT32_C(0xE0) | (code_point >> 12));
        target[1] = (char)(UINT32_C(0x80) | ((code_point >> 6) & UINT32_C(0x3F)));
        target[2] = (char)(UINT32_C(0x80) | (code_point & UINT32_C(0x3F)));
        return 3;
    }
    target[0] = (char)(UINT32_C(0xF0) | (code_point >> 18));
    target[1] = (char)(UINT32_C(0x80) | ((code_point >> 12) & UINT32_C(0x3F)));
    target[2] = (char)(UINT32_C(0x80) | ((code_point >> 6) & UINT32_C(0x3F)));
    target[3] = (char)(UINT32_C(0x80) | (code_point & UINT32_C(0x3F)));
    return 4;
}

// The five predefined entities. The body span excludes '&' and ';'. Character
// references are deliberately not accepted here: "&amp;" is an entity, while
// "&amp" is a malformed reference and must not decay into something valid.
static usfx_status entity_decode_named(const char *body_bytes, uint32_t body_length,
    uint32_t *code_point)
{
    assert(body_bytes != NULL);
    assert(code_point != NULL);
    assert(body_length > 0);
    if (body_length == 2) {
        if (memcmp(body_bytes, "lt", 2) == 0) {
            *code_point = (uint32_t)'<';
            return USFX_OK;
        }
        if (memcmp(body_bytes, "gt", 2) == 0) {
            *code_point = (uint32_t)'>';
            return USFX_OK;
        }
        return USFX_ERR_BAD_ENTITY;
    }
    if (body_length == 3) {
        if (memcmp(body_bytes, "amp", 3) == 0) {
            *code_point = (uint32_t)'&';
            return USFX_OK;
        }
        return USFX_ERR_BAD_ENTITY;
    }
    if (body_length == 4) {
        if (memcmp(body_bytes, "quot", 4) == 0) {
            *code_point = (uint32_t)'"';
            return USFX_OK;
        }
        if (memcmp(body_bytes, "apos", 4) == 0) {
            *code_point = (uint32_t)'\'';
            return USFX_OK;
        }
        return USFX_ERR_BAD_ENTITY;
    }
    return USFX_ERR_BAD_ENTITY;
}

// Numeric character references. The contract bounds hexadecimal references to
// seven digits; decimal references are bounded by the value check, which also
// keeps the accumulator inside uint32_t (it exits at the first value above the
// Unicode ceiling).
static usfx_status entity_decode_number(const char *body_bytes, uint32_t body_length,
    uint32_t *code_point)
{
    assert(body_bytes != NULL);
    assert(code_point != NULL);
    assert(body_length > 0);
    uint32_t cursor = 0;
    uint32_t radix = 10;
    if (body_bytes[0] == 'x' || body_bytes[0] == 'X') {
        radix = 16;
        cursor = 1;
        if (body_length == 1) {
            return USFX_ERR_BAD_ENTITY;
        }
        if (body_length - 1 > 7) {
            return USFX_ERR_BAD_ENTITY;
        }
    }
    uint32_t value = 0;
    for (; cursor < body_length; cursor += 1) {
        uint32_t digit = digit_value(body_bytes[cursor]);
        if (digit >= radix) {
            return USFX_ERR_BAD_ENTITY;
        }
        value = value * radix + digit;
        if (value > UINT32_C(0x10FFFF)) {
            return USFX_ERR_ENTITY_RANGE;
        }
    }
    assert(value <= UINT32_C(0x10FFFF));
    *code_point = value;
    return USFX_OK;
}

// Decode one '&'-reference starting at *source_offset_bytes. On success both
// offsets advance; on failure they are left where they were so the caller can
// report the offending construct.
static usfx_status entity_decode_one(const char *source_bytes, uint32_t source_length_bytes,
    uint32_t *source_offset_bytes, char *target, uint32_t target_capacity,
    uint32_t *target_offset_bytes)
{
    assert(source_bytes != NULL);
    assert(source_offset_bytes != NULL);
    assert(target_offset_bytes != NULL);
    assert(*source_offset_bytes < source_length_bytes);
    assert(source_bytes[*source_offset_bytes] == '&');

    // Bound the scan so a stray '&' in prose cannot scan to end of document.
    // The exact per-form limits live in the decoders below: hexadecimal
    // references allow at most seven digits, and any numeric value above
    // U+10FFFF is rejected as a range error rather than as a syntax error.
    const uint32_t body_bytes_max = 16;
    uint32_t cursor = *source_offset_bytes + 1;
    uint32_t body_start = cursor;
    while (cursor < source_length_bytes) {
        if (source_bytes[cursor] == ';') {
            break;
        }
        if (cursor - body_start == body_bytes_max) {
            return USFX_ERR_BAD_ENTITY;
        }
        cursor += 1;
    }
    if (cursor >= source_length_bytes) {
        return USFX_ERR_BAD_ENTITY;
    }
    uint32_t body_length = cursor - body_start;
    if (body_length == 0) {
        return USFX_ERR_BAD_ENTITY;
    }

    uint32_t code_point = 0;
    usfx_status status;
    if (source_bytes[body_start] == '#') {
        // "&#;" names neither an entity nor a number: the digits must exist.
        if (body_length == 1) {
            return USFX_ERR_BAD_ENTITY;
        }
        status = entity_decode_number(source_bytes + body_start + 1, body_length - 1,
            &code_point);
    } else {
        status = entity_decode_named(source_bytes + body_start, body_length, &code_point);
    }
    if (status != USFX_OK) {
        return status;
    }
    // Surrogate halves would re-encode as ill-formed UTF-8, and XML forbids
    // character references to them; emitting them would break the library's
    // promise that decoded output is valid UTF-8.
    if (code_point >= UINT32_C(0xD800) && code_point <= UINT32_C(0xDFFF)) {
        return USFX_ERR_ENTITY_RANGE;
    }

    uint32_t encoded_length_bytes = utf8_length_bytes(code_point);
    if (*target_offset_bytes > target_capacity) {
        return USFX_ERR_TEXT_OVERFLOW;
    }
    if (target_capacity - *target_offset_bytes < encoded_length_bytes) {
        return USFX_ERR_TEXT_OVERFLOW;
    }
    uint32_t written = utf8_encode(code_point, target + *target_offset_bytes);
    assert(written == encoded_length_bytes);
    *target_offset_bytes += written;
    *source_offset_bytes = cursor + 1;
    return USFX_OK;
}

usfx_status usfx_entity_decode_into(char *target, uint32_t target_capacity,
    const char *source_bytes, uint32_t source_length_bytes,
    uint32_t *decoded_length_bytes, uint32_t *error_offset_bytes)
{
    assert(target != NULL);
    assert(decoded_length_bytes != NULL);
    assert(source_bytes != NULL || source_length_bytes == 0);
    assert(target_capacity <= UINT32_MAX);

    uint32_t source_offset_bytes = 0;
    uint32_t target_offset_bytes = 0;
    while (source_offset_bytes < source_length_bytes) {
        if (source_bytes[source_offset_bytes] == '&') {
            uint32_t entity_offset_bytes = source_offset_bytes;
            usfx_status status = entity_decode_one(source_bytes, source_length_bytes,
                &source_offset_bytes, target, target_capacity, &target_offset_bytes);
            if (status != USFX_OK) {
                if (error_offset_bytes != NULL) {
                    *error_offset_bytes = entity_offset_bytes;
                }
                return status;
            }
        } else {
            if (target_offset_bytes >= target_capacity) {
                if (error_offset_bytes != NULL) {
                    *error_offset_bytes = source_offset_bytes;
                }
                return USFX_ERR_TEXT_OVERFLOW;
            }
            target[target_offset_bytes] = source_bytes[source_offset_bytes];
            target_offset_bytes += 1;
            source_offset_bytes += 1;
        }
    }
    assert(target_offset_bytes <= source_length_bytes);
    *decoded_length_bytes = target_offset_bytes;
    return USFX_OK;
}

usfx_status usfx_entity_decode(char *target, uint32_t target_capacity,
    const char *source_bytes, uint32_t source_length_bytes,
    uint32_t *decoded_length_bytes)
{
    assert(target != NULL);
    assert(decoded_length_bytes != NULL);
    assert(source_bytes != NULL || source_length_bytes == 0);
    // The contract guarantees room for the worst case: every source byte could
    // survive as one output byte. Entities only ever shrink, so this holds.
    assert(target_capacity >= source_length_bytes);

    uint32_t decoded_length = 0;
    usfx_status status = usfx_entity_decode_into(target, target_capacity, source_bytes,
        source_length_bytes, &decoded_length, NULL);
    if (status == USFX_OK) {
        assert(decoded_length <= source_length_bytes);
        *decoded_length_bytes = decoded_length;
    }
    return status;
}
