// lexicon.h — offline lexicon blob contract.
//
// The blob is produced by scripts/build_lexicon.zig and validated by the native
// lexicon suite and the WASM adapter. The scholarly Greek table is present but
// zero-filled by the Phase B ruling until a curated mapping is approved.
//
// The blob is a read-only, little-endian image. It contains no pointers: every
// offset is relative to the blob or to the string pool, so the same bytes can
// be copied into WASM memory and validated once.
//
// SPDX-License-Identifier: MIT

#ifndef USFX_LEXICON_H
#define USFX_LEXICON_H

#include <stdbool.h>
#include <stdint.h>

#define USFX_LEXICON_MAGIC "USFXLEX1"
#define USFX_LEXICON_MAGIC_BYTES 8u
#define USFX_LEXICON_VERSION 1u

// Two languages and two scholarly layers are fixed in version 1. The tables
// are ordered primary Hebrew, primary Greek, scholarly Hebrew, scholarly Greek.
// The scholarly Greek table is structurally present for ABI stability but is
// zero-filled until a curated Abbott-Smith mapping is approved.
#define USFX_LEXICON_LANGUAGE_COUNT 2u
#define USFX_LEXICON_LAYER_COUNT 2u
#define USFX_LEXICON_TABLE_COUNT 4u
#define USFX_LEXICON_HEBREW 0u
#define USFX_LEXICON_GREEK 1u
#define USFX_LEXICON_PRIMARY 0u
#define USFX_LEXICON_SCHOLARLY 1u

// Strong's numbering ranges. Greek has 135 empty slots inside 1..5624 because
// the shipped CrossWire module lacks those numbers; the witness OSIS file has
// them. A zero/zero span means "no entry"; an offset of zero with a nonzero
// length is a real first entry in the pool.
#define USFX_LEXICON_HEBREW_BASE 1u
#define USFX_LEXICON_HEBREW_COUNT 8674u
#define USFX_LEXICON_GREEK_BASE 1u
#define USFX_LEXICON_GREEK_COUNT 5624u

typedef struct usfx_lexicon_span {
    uint32_t offset_bytes; // relative to string_pool_offset_bytes
    uint32_t length_bytes; // zero with offset zero means a gap
} usfx_lexicon_span;

typedef struct usfx_lexicon_header {
    uint8_t magic[USFX_LEXICON_MAGIC_BYTES]; // "USFXLEX1"
    uint32_t version;                         // USFX_LEXICON_VERSION
    uint32_t header_bytes;                    // sizeof(usfx_lexicon_header)
    uint32_t blob_bytes;                      // total image length
    uint32_t string_pool_offset_bytes;        // 4-byte aligned
    uint32_t string_pool_length_bytes;

    uint32_t table_count; // USFX_LEXICON_TABLE_COUNT
    uint32_t reserved0;

    // Each table is an array of usfx_lexicon_span, little-endian, 4-aligned.
    uint32_t primary_hebrew_base;
    uint32_t primary_hebrew_count;
    uint32_t primary_hebrew_offset_bytes;

    uint32_t primary_greek_base;
    uint32_t primary_greek_count;
    uint32_t primary_greek_offset_bytes;

    uint32_t scholarly_hebrew_base;
    uint32_t scholarly_hebrew_count;
    uint32_t scholarly_hebrew_offset_bytes;

    uint32_t scholarly_greek_base;
    uint32_t scholarly_greek_count;
    uint32_t scholarly_greek_offset_bytes;

    uint32_t reserved[3];
} usfx_lexicon_header;

// A validated view aliases the blob. It allocates nothing and owns nothing.
typedef struct usfx_lexicon_view {
    const uint8_t *bytes;
    uint32_t length_bytes;
    const usfx_lexicon_header *header;
    const usfx_lexicon_span *primary_hebrew;
    const usfx_lexicon_span *primary_greek;
    const usfx_lexicon_span *scholarly_hebrew;
    const usfx_lexicon_span *scholarly_greek;
    const uint8_t *string_pool;
    uint32_t string_pool_length_bytes;
} usfx_lexicon_view;

typedef struct usfx_lexicon_result {
    usfx_lexicon_span primary;   // Strong's primary definition
    usfx_lexicon_span scholarly; // BDB or Abbott-Smith scholarly layer
} usfx_lexicon_result;

// Validate the complete image, including tables and every non-gap string span.
// The view is filled only on success; false means the blob is unusable. No
// partial or guessed interpretation is returned.
bool usfx_lexicon_blob_validate(const uint8_t *blob_bytes,
    uint32_t blob_length_bytes, usfx_lexicon_view *view_out);

// Resolve an H/G code ("H4467", "G5620"; uppercase, decimal digits) through the
// direct index. Returns 1 when either layer has text and 0 for a gap/unknown
// code. On 0 both spans are zeroed. Spans are relative to the validated view's
// string pool; callers use them only with that same view.
uint32_t usfx_lexicon_entry(const usfx_lexicon_view *view,
    const char *code_bytes, uint32_t code_length_bytes,
    usfx_lexicon_result *result_out);

// Entry text is UTF-8 plain text, not HTML or TEI: build_lexicon flattens
// markup, decodes entities, collapses whitespace to single spaces, replaces raw
// 0x8A bytes in the Hebrew module, and rejects NUL bytes. The popup can therefore
// insert a span with textContent and needs no HTML parser.
//
// Layout invariants:
//   header | tables (aligned 4) | string pool | optional trailing padding
//   every table offset is 4-aligned and count * sizeof(span) is in bounds
//   every non-gap span is in [pool, pool + pool_length)
//   every gap is exactly offset == 0 && length == 0
//   table_count == 4, version == 1, magic == "USFXLEX1"
//   base <= number < base + count; base + count never overflows uint32_t
//
// These assertions document the ABI shape and are compiled by the native suite.
#ifndef __cplusplus
_Static_assert(USFX_LEXICON_MAGIC_BYTES == 8u, "magic must stay eight bytes");
_Static_assert(USFX_LEXICON_VERSION == 1u, "draft version is one");
_Static_assert(USFX_LEXICON_TABLE_COUNT == 4u, "four direct-index tables");
_Static_assert(sizeof(usfx_lexicon_span) == 2u * sizeof(uint32_t),
    "spans are two little-endian u32 values");
_Static_assert(sizeof(usfx_lexicon_result) == 2u * sizeof(usfx_lexicon_span),
    "result carries primary and scholarly spans");
_Static_assert(sizeof(usfx_lexicon_header) == 96u,
    "header layout is frozen at 96 bytes for version 1");
_Static_assert(USFX_LEXICON_HEBREW_COUNT == 8674u,
    "Hebrew Strong's range is 1..8674");
_Static_assert(USFX_LEXICON_GREEK_COUNT == 5624u,
    "Greek Strong's range is 1..5624");
#endif

#endif // USFX_LEXICON_H
