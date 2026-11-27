// stream.c — compile a USFX document into the M2 record stream and BCV index.
//
// The compiler is a listener on the M1 tokenizer: every callback appends one
// record or one pool blob, and a small amount of state tracks the open book,
// chapter, and verse. No second pass over the input and no allocation. The
// book vocabulary lives here rather than in tags.c because it is document
// structure, not XML syntax: tags.c answers "is this an element name?", while
// this table answers "which book is GEN?".
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include "internal.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

// The header asserts the same relationships for its own consumers; repeating
// them here keeps the implementation honest even if the header is ever built
// without those checks.
_Static_assert(sizeof(uint32_t) == 4, "u32 must be exactly four bytes");
_Static_assert(sizeof(usfx_record) == 8, "a record must stay exactly eight bytes");
_Static_assert((uint32_t)USFX_RECORD_ELEMENT_START_MIN == (uint32_t)USFX_ELEMENT_ADD,
    "element-start ops must begin at the first real element id");
_Static_assert((uint32_t)USFX_RECORD_ELEMENT_START_MAX == (uint32_t)USFX_ELEMENT_ZCY,
    "element-start ops must end at the last real element id");
_Static_assert((uint32_t)USFX_ELEMENT_COUNT <= (uint32_t)USFX_RECORD_ELEMENT_END,
    "element ids must not collide with the reserved record ops");
_Static_assert(USFX_POOL_OFFSET_NONE == 0, "the no-attributes sentinel must be zero");
_Static_assert(USFX_BOOK_OTHER == USFX_BOOK_ZEP + 1,
    "USFX_BOOK_OTHER must follow the alphabetical book range");
_Static_assert(USFX_BOOK_COUNT == USFX_BOOK_OTHER + 1,
    "USFX_BOOK_COUNT must be one past USFX_BOOK_OTHER");
_Static_assert(USFX_BOOK_COUNT == 86, "84 named books plus OTHER and COUNT");
_Static_assert(sizeof(usfx_book_entry) % sizeof(uint32_t) == 0,
    "index entries must contain only explicit u32 fields");
_Static_assert(sizeof(usfx_chapter_entry) % sizeof(uint32_t) == 0,
    "index entries must contain only explicit u32 fields");
_Static_assert(sizeof(usfx_verse_entry) % sizeof(uint32_t) == 0,
    "index entries must contain only explicit u32 fields");

// ---------------------------------------------------------------------------
// Book vocabulary.
// ---------------------------------------------------------------------------
//
// One table serves both directions: index by usfx_book id for the name, scan it
// for the code. Lookup runs once per <book> (at most a few hundred per
// document), so a linear scan costs nothing measurable and keeps the enum, the
// table, and the tests trivially checkable against the same list. The XML
// hot path is the element/attribute lookup in tags.c, which does use a switch.

static const char *const book_codes[USFX_BOOK_COUNT] = {
    [USFX_BOOK_NONE] = "null",
    [USFX_BOOK_1CH] = "1CH",
    [USFX_BOOK_1CO] = "1CO",
    [USFX_BOOK_1ES] = "1ES",
    [USFX_BOOK_1JN] = "1JN",
    [USFX_BOOK_1KI] = "1KI",
    [USFX_BOOK_1MA] = "1MA",
    [USFX_BOOK_1PE] = "1PE",
    [USFX_BOOK_1SA] = "1SA",
    [USFX_BOOK_1TH] = "1TH",
    [USFX_BOOK_1TI] = "1TI",
    [USFX_BOOK_2CH] = "2CH",
    [USFX_BOOK_2CO] = "2CO",
    [USFX_BOOK_2ES] = "2ES",
    [USFX_BOOK_2JN] = "2JN",
    [USFX_BOOK_2KI] = "2KI",
    [USFX_BOOK_2MA] = "2MA",
    [USFX_BOOK_2PE] = "2PE",
    [USFX_BOOK_2SA] = "2SA",
    [USFX_BOOK_2TH] = "2TH",
    [USFX_BOOK_2TI] = "2TI",
    [USFX_BOOK_3JN] = "3JN",
    [USFX_BOOK_3MA] = "3MA",
    [USFX_BOOK_4MA] = "4MA",
    [USFX_BOOK_ACT] = "ACT",
    [USFX_BOOK_AMO] = "AMO",
    [USFX_BOOK_BAK] = "BAK",
    [USFX_BOOK_BAR] = "BAR",
    [USFX_BOOK_COL] = "COL",
    [USFX_BOOK_DAG] = "DAG",
    [USFX_BOOK_DAN] = "DAN",
    [USFX_BOOK_DEU] = "DEU",
    [USFX_BOOK_ECC] = "ECC",
    [USFX_BOOK_EPH] = "EPH",
    [USFX_BOOK_ESG] = "ESG",
    [USFX_BOOK_EST] = "EST",
    [USFX_BOOK_EXO] = "EXO",
    [USFX_BOOK_EZK] = "EZK",
    [USFX_BOOK_EZR] = "EZR",
    [USFX_BOOK_FRT] = "FRT",
    [USFX_BOOK_GAL] = "GAL",
    [USFX_BOOK_GEN] = "GEN",
    [USFX_BOOK_GLO] = "GLO",
    [USFX_BOOK_HAB] = "HAB",
    [USFX_BOOK_HAG] = "HAG",
    [USFX_BOOK_HEB] = "HEB",
    [USFX_BOOK_HOS] = "HOS",
    [USFX_BOOK_ISA] = "ISA",
    [USFX_BOOK_JAS] = "JAS",
    [USFX_BOOK_JDG] = "JDG",
    [USFX_BOOK_JDT] = "JDT",
    [USFX_BOOK_JER] = "JER",
    [USFX_BOOK_JHN] = "JHN",
    [USFX_BOOK_JOB] = "JOB",
    [USFX_BOOK_JOL] = "JOL",
    [USFX_BOOK_JON] = "JON",
    [USFX_BOOK_JOS] = "JOS",
    [USFX_BOOK_JUD] = "JUD",
    [USFX_BOOK_LAM] = "LAM",
    [USFX_BOOK_LEV] = "LEV",
    [USFX_BOOK_LUK] = "LUK",
    [USFX_BOOK_MAL] = "MAL",
    [USFX_BOOK_MAN] = "MAN",
    [USFX_BOOK_MAT] = "MAT",
    [USFX_BOOK_MIC] = "MIC",
    [USFX_BOOK_MRK] = "MRK",
    [USFX_BOOK_NAM] = "NAM",
    [USFX_BOOK_NEH] = "NEH",
    [USFX_BOOK_NUM] = "NUM",
    [USFX_BOOK_OBA] = "OBA",
    [USFX_BOOK_PHM] = "PHM",
    [USFX_BOOK_PHP] = "PHP",
    [USFX_BOOK_PRO] = "PRO",
    [USFX_BOOK_PS2] = "PS2",
    [USFX_BOOK_PSA] = "PSA",
    [USFX_BOOK_REV] = "REV",
    [USFX_BOOK_ROM] = "ROM",
    [USFX_BOOK_RUT] = "RUT",
    [USFX_BOOK_SIR] = "SIR",
    [USFX_BOOK_SNG] = "SNG",
    [USFX_BOOK_TIT] = "TIT",
    [USFX_BOOK_TOB] = "TOB",
    [USFX_BOOK_WIS] = "WIS",
    [USFX_BOOK_ZEC] = "ZEC",
    [USFX_BOOK_ZEP] = "ZEP",
    [USFX_BOOK_OTHER] = "other",
};

// English display names sit next to the code vocabulary because M5 renders the
// book list in C. These are presentation data, not enum ABI: a localisation may
// replace them without renumbering books.
static const char *const book_display_names[USFX_BOOK_COUNT] = {
    [USFX_BOOK_NONE] = "null",
    [USFX_BOOK_1CH] = "1 Chronicles",
    [USFX_BOOK_1CO] = "1 Corinthians",
    [USFX_BOOK_1ES] = "1 Esdras",
    [USFX_BOOK_1JN] = "1 John",
    [USFX_BOOK_1KI] = "1 Kings",
    [USFX_BOOK_1MA] = "1 Maccabees",
    [USFX_BOOK_1PE] = "1 Peter",
    [USFX_BOOK_1SA] = "1 Samuel",
    [USFX_BOOK_1TH] = "1 Thessalonians",
    [USFX_BOOK_1TI] = "1 Timothy",
    [USFX_BOOK_2CH] = "2 Chronicles",
    [USFX_BOOK_2CO] = "2 Corinthians",
    [USFX_BOOK_2ES] = "2 Esdras",
    [USFX_BOOK_2JN] = "2 John",
    [USFX_BOOK_2KI] = "2 Kings",
    [USFX_BOOK_2MA] = "2 Maccabees",
    [USFX_BOOK_2PE] = "2 Peter",
    [USFX_BOOK_2SA] = "2 Samuel",
    [USFX_BOOK_2TH] = "2 Thessalonians",
    [USFX_BOOK_2TI] = "2 Timothy",
    [USFX_BOOK_3JN] = "3 John",
    [USFX_BOOK_3MA] = "3 Maccabees",
    [USFX_BOOK_4MA] = "4 Maccabees",
    [USFX_BOOK_ACT] = "Acts",
    [USFX_BOOK_AMO] = "Amos",
    [USFX_BOOK_BAK] = "Back Matter",
    [USFX_BOOK_BAR] = "Baruch",
    [USFX_BOOK_COL] = "Colossians",
    [USFX_BOOK_DAG] = "Daniel (Greek)",
    [USFX_BOOK_DAN] = "Daniel",
    [USFX_BOOK_DEU] = "Deuteronomy",
    [USFX_BOOK_ECC] = "Ecclesiastes",
    [USFX_BOOK_EPH] = "Ephesians",
    [USFX_BOOK_ESG] = "Esther (Greek)",
    [USFX_BOOK_EST] = "Esther",
    [USFX_BOOK_EXO] = "Exodus",
    [USFX_BOOK_EZK] = "Ezekiel",
    [USFX_BOOK_EZR] = "Ezra",
    [USFX_BOOK_FRT] = "Front Matter",
    [USFX_BOOK_GAL] = "Galatians",
    [USFX_BOOK_GEN] = "Genesis",
    [USFX_BOOK_GLO] = "Glossary",
    [USFX_BOOK_HAB] = "Habakkuk",
    [USFX_BOOK_HAG] = "Haggai",
    [USFX_BOOK_HEB] = "Hebrews",
    [USFX_BOOK_HOS] = "Hosea",
    [USFX_BOOK_ISA] = "Isaiah",
    [USFX_BOOK_JAS] = "James",
    [USFX_BOOK_JDG] = "Judges",
    [USFX_BOOK_JDT] = "Judith",
    [USFX_BOOK_JER] = "Jeremiah",
    [USFX_BOOK_JHN] = "John",
    [USFX_BOOK_JOB] = "Job",
    [USFX_BOOK_JOL] = "Joel",
    [USFX_BOOK_JON] = "Jonah",
    [USFX_BOOK_JOS] = "Joshua",
    [USFX_BOOK_JUD] = "Jude",
    [USFX_BOOK_LAM] = "Lamentations",
    [USFX_BOOK_LEV] = "Leviticus",
    [USFX_BOOK_LUK] = "Luke",
    [USFX_BOOK_MAL] = "Malachi",
    [USFX_BOOK_MAN] = "Manasseh",
    [USFX_BOOK_MAT] = "Matthew",
    [USFX_BOOK_MIC] = "Micah",
    [USFX_BOOK_MRK] = "Mark",
    [USFX_BOOK_NAM] = "Nahum",
    [USFX_BOOK_NEH] = "Nehemiah",
    [USFX_BOOK_NUM] = "Numbers",
    [USFX_BOOK_OBA] = "Obadiah",
    [USFX_BOOK_PHM] = "Philemon",
    [USFX_BOOK_PHP] = "Philippians",
    [USFX_BOOK_PRO] = "Proverbs",
    [USFX_BOOK_PS2] = "Psalm 151",
    [USFX_BOOK_PSA] = "Psalms",
    [USFX_BOOK_REV] = "Revelation",
    [USFX_BOOK_ROM] = "Romans",
    [USFX_BOOK_RUT] = "Ruth",
    [USFX_BOOK_SIR] = "Sirach",
    [USFX_BOOK_SNG] = "Song of Songs",
    [USFX_BOOK_TIT] = "Titus",
    [USFX_BOOK_TOB] = "Tobit",
    [USFX_BOOK_WIS] = "Wisdom",
    [USFX_BOOK_ZEC] = "Zechariah",
    [USFX_BOOK_ZEP] = "Zephaniah",
    [USFX_BOOK_OTHER] = "Other",
};

_Static_assert(sizeof(book_display_names) / sizeof(book_display_names[0])
        == USFX_BOOK_COUNT,
    "display name table must cover every id");


uint32_t usfx_book_lookup(const char *code_bytes, uint32_t code_length)
{
    assert(code_bytes != NULL || code_length == 0);
    if (code_length == 0) {
        return USFX_BOOK_NONE;
    }
    if (code_length != 3) {
        return USFX_BOOK_OTHER;
    }
    for (uint32_t book = 1; book < (uint32_t)USFX_BOOK_OTHER; book += 1) {
        assert(book_codes[book] != NULL);
        if (memcmp(code_bytes, book_codes[book], 3) == 0) {
            return book;
        }
    }
    return USFX_BOOK_OTHER;
}

uint32_t usfx_book_testament(uint32_t book)
{
    // The enum is alphabetical, not canonical: a numeric MAT..REV range would
    // swallow AMOS and miss ACT. Membership is therefore an explicit set.
    static const uint32_t new_testament[] = {
        USFX_BOOK_MAT, USFX_BOOK_MRK, USFX_BOOK_LUK, USFX_BOOK_JHN,
        USFX_BOOK_ACT, USFX_BOOK_ROM, USFX_BOOK_1CO, USFX_BOOK_2CO,
        USFX_BOOK_GAL, USFX_BOOK_EPH, USFX_BOOK_PHP, USFX_BOOK_COL,
        USFX_BOOK_1TH, USFX_BOOK_2TH, USFX_BOOK_1TI, USFX_BOOK_2TI,
        USFX_BOOK_TIT, USFX_BOOK_PHM, USFX_BOOK_HEB, USFX_BOOK_JAS,
        USFX_BOOK_1PE, USFX_BOOK_2PE, USFX_BOOK_1JN, USFX_BOOK_2JN,
        USFX_BOOK_3JN, USFX_BOOK_JUD, USFX_BOOK_REV,
    };
    // Front/back matter and the deuterocanon are neither OT nor NT here: the
    // page uses this answer to pick a translation, not to judge canonicity.
    static const uint32_t other_books[] = {
        USFX_BOOK_FRT, USFX_BOOK_BAK, USFX_BOOK_GLO, USFX_BOOK_1ES,
        USFX_BOOK_1MA, USFX_BOOK_2ES, USFX_BOOK_2MA, USFX_BOOK_3MA,
        USFX_BOOK_4MA, USFX_BOOK_BAR, USFX_BOOK_DAG, USFX_BOOK_ESG,
        USFX_BOOK_JDT, USFX_BOOK_MAN, USFX_BOOK_PS2, USFX_BOOK_SIR,
        USFX_BOOK_TOB, USFX_BOOK_WIS,
    };
    const uint32_t nt_count = sizeof(new_testament) / sizeof(new_testament[0]);
    const uint32_t other_count = sizeof(other_books) / sizeof(other_books[0]);
    assert(book <= USFX_BOOK_OTHER);
    assert(book < USFX_BOOK_COUNT);
    for (uint32_t index = 0; index < nt_count; index += 1) {
        if (new_testament[index] == book) {
            return 1;
        }
    }
    if (book == USFX_BOOK_NONE || book == USFX_BOOK_OTHER) {
        return 2;
    }
    for (uint32_t index = 0; index < other_count; index += 1) {
        if (other_books[index] == book) {
            return 2;
        }
    }
    return 0;
}

const char *usfx_book_display_name(uint32_t book)
{
    assert(book_display_names[USFX_BOOK_NONE] != NULL);
    assert(sizeof(book_display_names) / sizeof(book_display_names[0])
        == USFX_BOOK_COUNT);
    if (book < USFX_BOOK_COUNT) {
        const char *name = book_display_names[book];
        assert(name != NULL);
        return name;
    }
    return "?";
}

const char *usfx_book_name(uint32_t book)
{
    assert(book_codes[USFX_BOOK_NONE] != NULL);
    assert(sizeof(book_codes) / sizeof(book_codes[0]) == USFX_BOOK_COUNT);
    if (book < USFX_BOOK_COUNT) {
        const char *name = book_codes[book];
        assert(name != NULL);
        return name;
    }
    return "?";
}

// ---------------------------------------------------------------------------
// Compile state and small leaves.
// ---------------------------------------------------------------------------

#define COMPILE_INDEX_NONE UINT32_MAX

typedef struct compile_context {
    const usfx_compile_buffers *buffers;
    usfx_status status;
    uint32_t error_line;
    uint32_t error_column;
    uint32_t error_offset_bytes;
    uint32_t error_element;
    uint32_t event_line;
    uint32_t event_column;
    uint32_t event_offset_bytes;
    uint32_t record_count;
    uint32_t pool_used_bytes;
    uint32_t book_count;
    uint32_t chapter_count;
    uint32_t verse_count;
    uint32_t depth;
    uint32_t element_stack[USFX_DEPTH_MAX];
    uint32_t book_open;          // index into buffers->books, or INDEX_NONE
    uint32_t chapter_open;       // index into buffers->chapters, or INDEX_NONE
    uint32_t current_book;       // usfx_book id of the open book
    uint32_t current_chapter;    // chapter number of the open chapter
} compile_context;

// Round a byte count up to the pool's 4-byte granularity. Every blob is padded
// so the next blob's u32 fields stay at 4-byte offsets even though attribute
// values have arbitrary lengths.
static uint32_t compile_pad4(uint32_t length_bytes)
{
    assert(length_bytes <= UINT32_MAX - 3);
    return (length_bytes + 3) & ~UINT32_C(3);
}

static uint32_t compile_current_element(const compile_context *context)
{
    assert(context != NULL);
    assert(context->depth <= USFX_DEPTH_MAX);
    if (context->depth == 0) {
        return USFX_ELEMENT_NONE;
    }
    return context->element_stack[context->depth - 1];
}

static void compile_push(compile_context *context, uint32_t element)
{
    assert(context != NULL);
    assert(element < USFX_ELEMENT_COUNT);
    assert(context->depth < USFX_DEPTH_MAX);
    context->element_stack[context->depth] = element;
    context->depth += 1;
}

static void compile_pop(compile_context *context)
{
    assert(context != NULL);
    assert(context->depth > 0);
    context->depth -= 1;
}

// Record the first failure with the position of the event that caused it. M1's
// tokenizer stops at its own first error, so a compiler error seen here always
// precedes any later parse error.
static usfx_status compile_fail(compile_context *context, usfx_status status,
    uint32_t element)
{
    assert(context != NULL);
    assert(status != USFX_OK);
    assert(context->status == USFX_OK);
    context->status = status;
    context->error_line = context->event_line;
    context->error_column = context->event_column;
    context->error_offset_bytes = context->event_offset_bytes;
    context->error_element = element;
    return status;
}

static uint32_t compile_find_attribute(const usfx_attr *attrs, uint32_t attr_count,
    uint32_t attribute)
{
    assert(attrs != NULL || attr_count == 0);
    assert(attr_count <= USFX_ATTRS_MAX);
    for (uint32_t index = 0; index < attr_count; index += 1) {
        if (attrs[index].name == attribute) {
            return index;
        }
    }
    return COMPILE_INDEX_NONE;
}

// A book id is exactly three ASCII uppercase letters or digits. The grammar is
// checked before classification so a malformed id cannot silently become OTHER.
static bool compile_book_code_is_valid(const char *code_bytes, uint32_t code_length)
{
    assert(code_bytes != NULL || code_length == 0);
    if (code_length != 3) {
        return false;
    }
    for (uint32_t index = 0; index < 3; index += 1) {
        char byte = code_bytes[index];
        if (byte >= 'A' && byte <= 'Z') {
            continue;
        }
        if (byte >= '0' && byte <= '9') {
            continue;
        }
        return false;
    }
    return true;
}

// Plain decimal, no sign, no whitespace, must fit uint32_t.
static bool compile_parse_uint32(const char *bytes, uint32_t length_bytes,
    uint32_t *value_out)
{
    assert(bytes != NULL || length_bytes == 0);
    assert(value_out != NULL);
    if (length_bytes == 0) {
        return false;
    }
    uint32_t value = 0;
    for (uint32_t index = 0; index < length_bytes; index += 1) {
        char byte = bytes[index];
        if (byte < '0' || byte > '9') {
            return false;
        }
        uint32_t digit = (uint32_t)(byte - '0');
        if (value > (UINT32_MAX - digit) / 10) {
            return false;
        }
        value = value * 10 + digit;
    }
    *value_out = value;
    return true;
}

// A verse id is "N" or "N-M". Only N is stored: USFX prints a range as one
// verse number, and the index must agree with what the reader sees.
static bool compile_parse_verse(const char *bytes, uint32_t length_bytes,
    uint32_t *start_out)
{
    assert(bytes != NULL || length_bytes == 0);
    assert(start_out != NULL);
    uint32_t cursor = 0;
    while (cursor < length_bytes) {
        char byte = bytes[cursor];
        if (byte < '0' || byte > '9') {
            break;
        }
        cursor += 1;
    }
    if (cursor == 0) {
        return false;
    }
    if (!compile_parse_uint32(bytes, cursor, start_out)) {
        return false;
    }
    if (cursor == length_bytes) {
        return true;
    }
    if (bytes[cursor] != '-') {
        return false;
    }
    cursor += 1;
    if (cursor == length_bytes) {
        return false;
    }
    uint32_t end_number = 0;
    if (!compile_parse_uint32(bytes + cursor, length_bytes - cursor, &end_number)) {
        return false;
    }
    // The end is deliberately not compared to the start: M5 flags descending
    // ranges, while compile preserves what the document said.
    (void)end_number;
    return true;
}

static uint32_t compile_next_pool_offset(const compile_context *context)
{
    assert(context != NULL);
    assert(context->pool_used_bytes % 4 == 0);
    if (context->pool_used_bytes == 0) {
        // Offset zero is the "no attributes" sentinel, so the first real blob
        // starts after the reserved word.
        return 4;
    }
    return context->pool_used_bytes;
}

static usfx_status compile_append_record(compile_context *context, uint32_t op,
    uint32_t payload, uint32_t element)
{
    assert(context != NULL);
    assert(context->status == USFX_OK);
    if (context->record_count >= context->buffers->records_capacity) {
        return compile_fail(context, USFX_ERR_RECORD_OVERFLOW, element);
    }
    assert(context->buffers->records != NULL);
    usfx_record *record = &context->buffers->records[context->record_count];
    record->op = op;
    record->payload = payload;
    context->record_count += 1;
    return USFX_OK;
}

// Total bytes of "u32 attr_count" plus every padded attribute record.
static uint64_t compile_attributes_size(const usfx_attr *attrs, uint32_t attr_count)
{
    assert(attrs != NULL || attr_count == 0);
    assert(attr_count <= USFX_ATTRS_MAX);
    uint64_t size_bytes = 4;
    for (uint32_t index = 0; index < attr_count; index += 1) {
        size_bytes += 8;
        size_bytes += compile_pad4(attrs[index].value_length_bytes);
    }
    return size_bytes;
}

static void compile_write_u32(char *pool, uint32_t offset_bytes, uint32_t value)
{
    assert(pool != NULL);
    assert(offset_bytes % 4 == 0);
    memcpy(pool + offset_bytes, &value, sizeof(value));
}

// Write the attribute blob and return the pool offset of the id value, if any.
// The capacity check happens before the first byte is written.
static usfx_status compile_write_attributes(compile_context *context,
    const usfx_attr *attrs, uint32_t attr_count, uint32_t offset_bytes,
    uint32_t element, uint32_t *id_value_offset_out)
{
    assert(context != NULL);
    assert(attrs != NULL);
    assert(attr_count > 0);
    assert(id_value_offset_out != NULL);
    uint64_t size_bytes = compile_attributes_size(attrs, attr_count);
    if (size_bytes > UINT32_MAX) {
        return compile_fail(context, USFX_ERR_POOL_OVERFLOW, element);
    }
    if (offset_bytes > context->buffers->pool_capacity_bytes) {
        return compile_fail(context, USFX_ERR_POOL_OVERFLOW, element);
    }
    if (size_bytes > context->buffers->pool_capacity_bytes - offset_bytes) {
        return compile_fail(context, USFX_ERR_POOL_OVERFLOW, element);
    }
    char *pool = context->buffers->pool;
    assert(pool != NULL);
    if (context->pool_used_bytes == 0) {
        assert(offset_bytes == 4);
        memset(pool, 0, offset_bytes);
    }
    compile_write_u32(pool, offset_bytes, attr_count);
    uint32_t cursor_bytes = offset_bytes + 4;
    uint32_t id_value_offset_bytes = 0;
    for (uint32_t index = 0; index < attr_count; index += 1) {
        uint32_t value_length_bytes = attrs[index].value_length_bytes;
        compile_write_u32(pool, cursor_bytes, attrs[index].name);
        cursor_bytes += 4;
        compile_write_u32(pool, cursor_bytes, value_length_bytes);
        cursor_bytes += 4;
        if (attrs[index].name == (uint32_t)USFX_ATTRIBUTE_ID) {
            id_value_offset_bytes = cursor_bytes;
        }
        if (value_length_bytes > 0) {
            assert(attrs[index].value_bytes != NULL);
            memcpy(pool + cursor_bytes, attrs[index].value_bytes, value_length_bytes);
        }
        uint32_t padded_bytes = compile_pad4(value_length_bytes);
        if (padded_bytes > value_length_bytes) {
            memset(pool + cursor_bytes + value_length_bytes, 0,
                padded_bytes - value_length_bytes);
        }
        cursor_bytes += padded_bytes;
    }
    assert(cursor_bytes == offset_bytes + (uint32_t)size_bytes);
    *id_value_offset_out = id_value_offset_bytes;
    context->pool_used_bytes = cursor_bytes;
    return USFX_OK;
}

// One text blob: u32 length, bytes, zero padding. Zero-length runs are filtered
// by the caller, so this always writes at least the length word.
static usfx_status compile_write_text(compile_context *context, const char *bytes,
    uint32_t length_bytes, uint32_t offset_bytes, uint32_t element)
{
    assert(context != NULL);
    assert(bytes != NULL || length_bytes == 0);
    assert(length_bytes > 0);
    uint32_t size_bytes = compile_pad4(4 + length_bytes);
    if (offset_bytes > context->buffers->pool_capacity_bytes) {
        return compile_fail(context, USFX_ERR_POOL_OVERFLOW, element);
    }
    if ((uint64_t)size_bytes > context->buffers->pool_capacity_bytes - offset_bytes) {
        return compile_fail(context, USFX_ERR_POOL_OVERFLOW, element);
    }
    char *pool = context->buffers->pool;
    assert(pool != NULL);
    if (context->pool_used_bytes == 0) {
        assert(offset_bytes == 4);
        memset(pool, 0, offset_bytes);
    }
    compile_write_u32(pool, offset_bytes, length_bytes);
    memcpy(pool + offset_bytes + 4, bytes, length_bytes);
    uint32_t padding_bytes = size_bytes - 4 - length_bytes;
    if (padding_bytes > 0) {
        memset(pool + offset_bytes + 4 + length_bytes, 0, padding_bytes);
    }
    context->pool_used_bytes = offset_bytes + size_bytes;
    return USFX_OK;
}

// Append an element-start record and, when present, its attribute blob. The
// record is reserved first so a full records buffer wins over a full pool.
static usfx_status compile_append_start(compile_context *context, uint32_t element,
    const usfx_attr *attrs, uint32_t attr_count, uint32_t *id_value_offset_out)
{
    assert(context != NULL);
    assert(attrs != NULL || attr_count == 0);
    assert(attr_count <= USFX_ATTRS_MAX);
    if (id_value_offset_out != NULL) {
        *id_value_offset_out = 0;
    }
    uint32_t blob_offset_bytes = 0;
    if (attr_count > 0) {
        blob_offset_bytes = compile_next_pool_offset(context);
    }
    usfx_status status = compile_append_record(context, element, blob_offset_bytes,
        element);
    if (status != USFX_OK) {
        return status;
    }
    if (attr_count > 0) {
        uint32_t id_value_offset_bytes = 0;
        status = compile_write_attributes(context, attrs, attr_count, blob_offset_bytes,
            element, &id_value_offset_bytes);
        if (status != USFX_OK) {
            return status;
        }
        if (id_value_offset_out != NULL) {
            *id_value_offset_out = id_value_offset_bytes;
        }
    }
    return USFX_OK;
}

// ---------------------------------------------------------------------------
// Index maintenance.
// ---------------------------------------------------------------------------

static void compile_close_chapter(compile_context *context, uint32_t record_end)
{
    assert(context != NULL);
    assert(context->chapter_open != COMPILE_INDEX_NONE);
    assert(record_end >= context->buffers->chapters[context->chapter_open].record_offset);
    usfx_chapter_entry *chapter = &context->buffers->chapters[context->chapter_open];
    chapter->record_end = record_end;
    assert(context->verse_count >= chapter->verse_first);
    chapter->verse_count = context->verse_count - chapter->verse_first;
    context->chapter_open = COMPILE_INDEX_NONE;
}

static usfx_status compile_book_start(compile_context *context, uint32_t element,
    const usfx_attr *attrs, uint32_t attr_count)
{
    assert(context != NULL);
    assert(context->status == USFX_OK);
    assert(element == USFX_ELEMENT_BOOK);
    if (context->depth != 1) {
        return compile_fail(context, USFX_ERR_BOOK_CONTEXT, element);
    }
    if (context->book_open != COMPILE_INDEX_NONE) {
        return compile_fail(context, USFX_ERR_BOOK_CONTEXT, element);
    }
    uint32_t id_index = compile_find_attribute(attrs, attr_count,
        (uint32_t)USFX_ATTRIBUTE_ID);
    if (id_index == COMPILE_INDEX_NONE) {
        return compile_fail(context, USFX_ERR_BOOK_CODE, element);
    }
    const usfx_attr *id_attr = &attrs[id_index];
    if (!compile_book_code_is_valid(id_attr->value_bytes, id_attr->value_length_bytes)) {
        return compile_fail(context, USFX_ERR_BOOK_CODE, element);
    }
    if (context->book_count >= context->buffers->books_capacity) {
        return compile_fail(context, USFX_ERR_BOOK_OVERFLOW, element);
    }
    uint32_t record_offset = context->record_count;
    uint32_t id_value_offset_bytes = 0;
    usfx_status status = compile_append_start(context, element, attrs, attr_count,
        &id_value_offset_bytes);
    if (status != USFX_OK) {
        return status;
    }
    usfx_book_entry *book = &context->buffers->books[context->book_count];
    uint32_t book_id = usfx_book_lookup(id_attr->value_bytes, id_attr->value_length_bytes);
    book->book = book_id;
    book->code_offset_bytes = id_value_offset_bytes;
    book->code_length_bytes = id_attr->value_length_bytes;
    book->record_offset = record_offset;
    book->record_end = 0;
    book->chapter_first = context->chapter_count;
    book->chapter_count = 0;
    context->book_open = context->book_count;
    context->book_count += 1;
    context->current_book = book_id;
    context->chapter_open = COMPILE_INDEX_NONE;
    return USFX_OK;
}

static usfx_status compile_chapter_start(compile_context *context, uint32_t element,
    const usfx_attr *attrs, uint32_t attr_count)
{
    assert(context != NULL);
    assert(context->status == USFX_OK);
    assert(element == USFX_ELEMENT_C || element == USFX_ELEMENT_CP);
    if (context->book_open == COMPILE_INDEX_NONE) {
        return compile_fail(context, USFX_ERR_CHAPTER_CONTEXT, element);
    }
    uint32_t id_index = compile_find_attribute(attrs, attr_count,
        (uint32_t)USFX_ATTRIBUTE_ID);
    if (id_index == COMPILE_INDEX_NONE) {
        return compile_fail(context, USFX_ERR_CHAPTER_NUMBER, element);
    }
    uint32_t number = 0;
    if (!compile_parse_uint32(attrs[id_index].value_bytes,
            attrs[id_index].value_length_bytes, &number)) {
        return compile_fail(context, USFX_ERR_CHAPTER_NUMBER, element);
    }
    if (context->chapter_count >= context->buffers->chapters_capacity) {
        return compile_fail(context, USFX_ERR_CHAPTER_OVERFLOW, element);
    }
    if (context->chapter_open != COMPILE_INDEX_NONE) {
        compile_close_chapter(context, context->record_count);
    }
    uint32_t record_offset = context->record_count;
    usfx_status status = compile_append_start(context, element, attrs, attr_count, NULL);
    if (status != USFX_OK) {
        return status;
    }
    usfx_chapter_entry *chapter = &context->buffers->chapters[context->chapter_count];
    chapter->book = context->current_book;
    chapter->book_index = context->book_open;
    chapter->number = number;
    chapter->record_offset = record_offset;
    chapter->record_end = 0;
    chapter->verse_first = context->verse_count;
    chapter->verse_count = 0;
    context->chapter_open = context->chapter_count;
    context->chapter_count += 1;
    context->current_chapter = number;
    return USFX_OK;
}

static usfx_status compile_verse_start(compile_context *context, uint32_t element,
    const usfx_attr *attrs, uint32_t attr_count)
{
    assert(context != NULL);
    assert(context->status == USFX_OK);
    assert(element == USFX_ELEMENT_V);
    if (context->chapter_open == COMPILE_INDEX_NONE) {
        return compile_fail(context, USFX_ERR_VERSE_CONTEXT, element);
    }
    uint32_t id_index = compile_find_attribute(attrs, attr_count,
        (uint32_t)USFX_ATTRIBUTE_ID);
    if (id_index == COMPILE_INDEX_NONE) {
        return compile_fail(context, USFX_ERR_VERSE_NUMBER, element);
    }
    uint32_t verse = 0;
    if (!compile_parse_verse(attrs[id_index].value_bytes,
            attrs[id_index].value_length_bytes, &verse)) {
        return compile_fail(context, USFX_ERR_VERSE_NUMBER, element);
    }
    if (context->verse_count >= context->buffers->verses_capacity) {
        return compile_fail(context, USFX_ERR_VERSE_OVERFLOW, element);
    }
    uint32_t record_offset = context->record_count;
    usfx_status status = compile_append_start(context, element, attrs, attr_count, NULL);
    if (status != USFX_OK) {
        return status;
    }
    usfx_verse_entry *entry = &context->buffers->verses[context->verse_count];
    entry->book = context->current_book;
    entry->chapter = context->current_chapter;
    entry->verse = verse;
    entry->record_offset = record_offset;
    context->verse_count += 1;
    return USFX_OK;
}

static usfx_status compile_book_end(compile_context *context)
{
    assert(context != NULL);
    assert(context->book_open != COMPILE_INDEX_NONE);
    if (context->chapter_open != COMPILE_INDEX_NONE) {
        compile_close_chapter(context, context->record_count);
    }
    usfx_book_entry *book = &context->buffers->books[context->book_open];
    book->record_end = context->record_count;
    assert(context->chapter_count >= book->chapter_first);
    uint32_t chapter_count = context->chapter_count - book->chapter_first;
    if (chapter_count == 0) {
        // Front matter, glossaries, and similar books have no c/cp records.
        // Synthesizing number 0 gives every book one chapter-scoped view while
        // preserving encounter order and the book's content range.
        if (context->chapter_count >= context->buffers->chapters_capacity) {
            return compile_fail(context, USFX_ERR_CHAPTER_OVERFLOW,
                USFX_ELEMENT_BOOK);
        }
        assert(book->record_offset < context->record_count);
        assert(book->record_offset < UINT32_MAX);
        usfx_chapter_entry *chapter =
            &context->buffers->chapters[context->chapter_count];
        chapter->book = book->book;
        chapter->book_index = context->book_open;
        chapter->number = 0;
        chapter->record_offset = book->record_offset + 1;
        chapter->record_end = book->record_end;
        chapter->verse_first = context->verse_count;
        chapter->verse_count = 0;
        context->chapter_count += 1;
        chapter_count = 1;
    }
    book->chapter_count = chapter_count;
    context->book_open = COMPILE_INDEX_NONE;
    context->chapter_open = COMPILE_INDEX_NONE;
    return USFX_OK;
}

// ---------------------------------------------------------------------------
// Tokenizer callbacks.
// ---------------------------------------------------------------------------

static void compile_on_event_position(void *context, uint32_t line, uint32_t column,
    uint32_t byte_offset)
{
    assert(context != NULL);
    assert(line >= 1);
    assert(column >= 1);
    compile_context *compile = context;
    compile->event_line = line;
    compile->event_column = column;
    compile->event_offset_bytes = byte_offset;
}

static void compile_on_element_start(void *context, uint32_t element,
    const usfx_attr *attrs, uint32_t attr_count)
{
    assert(context != NULL);
    assert(attrs != NULL || attr_count == 0);
    compile_context *compile = context;
    if (compile->status != USFX_OK) {
        // Keep depth balanced so the matching end event can pop cleanly. The
        // compile has already failed; no further output is produced.
        compile_push(compile, element);
        return;
    }
    usfx_status status = USFX_OK;
    if (compile->depth == 0) {
        if (element != USFX_ELEMENT_USFX) {
            status = compile_fail(compile, USFX_ERR_ROOT_ELEMENT, element);
        } else {
            status = compile_append_start(compile, element, attrs, attr_count, NULL);
        }
    } else if (element == USFX_ELEMENT_BOOK) {
        status = compile_book_start(compile, element, attrs, attr_count);
    } else if (element == USFX_ELEMENT_C || element == USFX_ELEMENT_CP) {
        status = compile_chapter_start(compile, element, attrs, attr_count);
    } else if (element == USFX_ELEMENT_V) {
        status = compile_verse_start(compile, element, attrs, attr_count);
    } else {
        status = compile_append_start(compile, element, attrs, attr_count, NULL);
    }
    (void)status;
    compile_push(compile, element);
}

static void compile_on_element_end(void *context, uint32_t element)
{
    assert(context != NULL);
    assert(element < USFX_ELEMENT_COUNT);
    compile_context *compile = context;
    if (compile->status != USFX_OK) {
        compile_pop(compile);
        return;
    }
    if (element == USFX_ELEMENT_BOOK) {
        if (compile_book_end(compile) != USFX_OK) {
            compile_pop(compile);
            return;
        }
    }
    // The status is deliberately not checked here: compile_append_record
    // records any failure in the context (via compile_fail), and later
    // callbacks short-circuit on it. This keeps the end handler shape flat.
    (void)compile_append_record(compile, USFX_RECORD_ELEMENT_END, element, element);
    compile_pop(compile);
}

static void compile_on_text(void *context, const char *bytes, uint32_t length_bytes)
{
    assert(context != NULL);
    assert(bytes != NULL || length_bytes == 0);
    compile_context *compile = context;
    if (compile->status != USFX_OK || length_bytes == 0) {
        return;
    }
    uint32_t element = compile_current_element(compile);
    uint32_t blob_offset_bytes = compile_next_pool_offset(compile);
    usfx_status status = compile_append_record(compile, USFX_RECORD_TEXT,
        blob_offset_bytes, element);
    if (status != USFX_OK) {
        return;
    }
    (void)compile_write_text(compile, bytes, length_bytes, blob_offset_bytes, element);
}

// ---------------------------------------------------------------------------
// Entry point.
// ---------------------------------------------------------------------------

usfx_status usfx_compile(const char *bytes, uint32_t length_bytes,
    const usfx_compile_buffers *buffers, usfx_doc *doc_out, usfx_diag *diag_out)
{
    assert(bytes != NULL || length_bytes == 0);
    assert(buffers != NULL);
    assert(doc_out != NULL);
    assert(buffers->records != NULL || buffers->records_capacity == 0);
    assert(buffers->pool != NULL || buffers->pool_capacity_bytes == 0);
    assert(buffers->books != NULL || buffers->books_capacity == 0);
    assert(buffers->chapters != NULL || buffers->chapters_capacity == 0);
    assert(buffers->verses != NULL || buffers->verses_capacity == 0);
    assert(USFX_ATTRS_MAX > 0);

    *doc_out = (usfx_doc){0};
    compile_context compile = {
        .buffers = buffers,
        .status = USFX_OK,
        .event_line = 1,
        .event_column = 1,
        .book_open = COMPILE_INDEX_NONE,
        .chapter_open = COMPILE_INDEX_NONE,
    };
    usfx_handlers handlers;
    handlers.context = &compile;
    handlers.on_element_start = compile_on_element_start;
    handlers.on_element_end = compile_on_element_end;
    handlers.on_text = compile_on_text;
    handlers.on_comment = NULL;
    handlers.on_event_position = compile_on_event_position;

    usfx_status parse_status = usfx_parse(bytes, length_bytes, &handlers, diag_out);
    if (compile.status != USFX_OK) {
        if (diag_out != NULL) {
            diag_out->line = compile.error_line;
            diag_out->column = compile.error_column;
            diag_out->byte_offset = compile.error_offset_bytes;
            diag_out->element = compile.error_element;
        }
        return compile.status;
    }
    if (parse_status != USFX_OK) {
        return parse_status;
    }

    assert(compile.depth == 0);
    assert(compile.record_count > 0);
    doc_out->records = buffers->records;
    doc_out->record_count = compile.record_count;
    doc_out->pool = buffers->pool;
    doc_out->pool_length_bytes = compile.pool_used_bytes;
    doc_out->books = buffers->books;
    doc_out->book_count = compile.book_count;
    doc_out->chapters = buffers->chapters;
    doc_out->chapter_count = compile.chapter_count;
    doc_out->verses = buffers->verses;
    doc_out->verse_count = compile.verse_count;
    return USFX_OK;
}

// ---------------------------------------------------------------------------
// Queries. Indices are programmer obligations, so violations assert.
// ---------------------------------------------------------------------------

uint32_t usfx_doc_book_count(const usfx_doc *doc)
{
    assert(doc != NULL);
    assert(doc->book_count <= UINT32_MAX);
    return doc->book_count;
}

uint32_t usfx_doc_book_id(const usfx_doc *doc, uint32_t book_index)
{
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    uint32_t book = doc->books[book_index].book;
    assert(book < USFX_BOOK_COUNT);
    return book;
}

uint32_t usfx_doc_book_code(const usfx_doc *doc, uint32_t book_index,
    uint32_t *code_offset_bytes_out)
{
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    assert(code_offset_bytes_out != NULL);
    const usfx_book_entry *book = &doc->books[book_index];
    assert(book->code_offset_bytes < doc->pool_length_bytes || book->code_length_bytes == 0);
    *code_offset_bytes_out = book->code_offset_bytes;
    return book->code_length_bytes;
}

// One code-comparison rule shared by raw-code lookup and reference parsing, so
// the page and the compiler cannot disagree about whether a spelling matches.
static bool doc_book_code_matches(const usfx_doc *doc, uint32_t book_index,
    const char *code_bytes, uint32_t code_length_bytes)
{
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    assert(code_bytes != NULL || code_length_bytes == 0);
    const usfx_book_entry *book = &doc->books[book_index];
    assert(book->code_offset_bytes <= doc->pool_length_bytes);
    assert(book->code_length_bytes
        <= doc->pool_length_bytes - book->code_offset_bytes);
    if (code_length_bytes == 0) {
        return book->code_length_bytes == 0;
    }
    return book->code_length_bytes == code_length_bytes
        && memcmp(doc->pool + book->code_offset_bytes, code_bytes,
               code_length_bytes) == 0;
}

uint32_t usfx_doc_book_index_of_code(const usfx_doc *doc,
    const char *code_bytes, uint32_t code_length_bytes)
{
    assert(doc != NULL);
    assert(code_bytes != NULL || code_length_bytes == 0);
    if (code_length_bytes == 0) {
        return USFX_INDEX_NONE;
    }
    for (uint32_t index = 0; index < doc->book_count; index += 1) {
        if (doc_book_code_matches(doc, index, code_bytes, code_length_bytes)) {
            return index;
        }
    }
    return USFX_INDEX_NONE;
}

static bool reference_parse_decimal(const char *bytes, uint32_t length_bytes,
    uint32_t *value_out)
{
    assert(bytes != NULL || length_bytes == 0);
    assert(value_out != NULL);
    if (length_bytes == 0) {
        return false;
    }
    uint32_t value = 0;
    for (uint32_t index = 0; index < length_bytes; index += 1) {
        unsigned char byte = (unsigned char)bytes[index];
        if (byte < '0' || byte > '9') {
            return false;
        }
        uint32_t digit = (uint32_t)(byte - '0');
        if (value > (UINT32_MAX - digit) / 10) {
            return false;
        }
        value = value * 10 + digit;
    }
    *value_out = value;
    return true;
}

typedef struct reference_parts {
    uint32_t code_length_bytes;
    uint32_t chapter_number;
    uint32_t verse_number;
    bool has_verse;
} reference_parts;

static bool reference_parse(const char *bytes, uint32_t length_bytes,
    reference_parts *parts)
{
    assert(bytes != NULL || length_bytes == 0);
    assert(parts != NULL);
    parts->code_length_bytes = 0;
    parts->chapter_number = 0;
    parts->verse_number = 0;
    parts->has_verse = false;
    if (length_bytes == 0) {
        return false;
    }
    uint32_t first_dot = USFX_INDEX_NONE;
    for (uint32_t index = 0; index < length_bytes; index += 1) {
        if (bytes[index] == '.') {
            first_dot = index;
            break;
        }
    }
    if (first_dot == USFX_INDEX_NONE || first_dot == 0) {
        return false;
    }
    uint32_t second_dot = USFX_INDEX_NONE;
    for (uint32_t index = first_dot + 1; index < length_bytes; index += 1) {
        if (bytes[index] == '.') {
            second_dot = index;
            break;
        }
    }
    uint32_t chapter_start = first_dot + 1;
    uint32_t chapter_end = second_dot == USFX_INDEX_NONE
        ? length_bytes : second_dot;
    if (!reference_parse_decimal(bytes + chapter_start,
            chapter_end - chapter_start, &parts->chapter_number)) {
        return false;
    }
    if (second_dot != USFX_INDEX_NONE) {
        uint32_t verse_start = second_dot + 1;
        if (!reference_parse_decimal(bytes + verse_start,
                length_bytes - verse_start, &parts->verse_number)) {
            return false;
        }
        parts->has_verse = true;
    }
    parts->code_length_bytes = first_dot;
    return true;
}

uint32_t usfx_doc_find_reference(const usfx_doc *doc,
    const char *reference_bytes, uint32_t reference_length_bytes,
    uint32_t *book_index_out, uint32_t *chapter_index_out,
    uint32_t *verse_number_out)
{
    assert(doc != NULL);
    assert(reference_bytes != NULL || reference_length_bytes == 0);
    assert(book_index_out != NULL);
    assert(chapter_index_out != NULL);
    assert(verse_number_out != NULL);
    *book_index_out = USFX_INDEX_NONE;
    *chapter_index_out = USFX_INDEX_NONE;
    *verse_number_out = 0;
    reference_parts parts;
    if (!reference_parse(reference_bytes, reference_length_bytes, &parts)) {
        return 0;
    }

    uint32_t book_index = USFX_INDEX_NONE;
    for (uint32_t index = 0; index < doc->book_count; index += 1) {
        if (doc_book_code_matches(doc, index, reference_bytes,
                parts.code_length_bytes)) {
            book_index = index;
            break;
        }
    }
    if (book_index == USFX_INDEX_NONE) {
        return 0;
    }
    const usfx_book_entry *book = &doc->books[book_index];
    assert(book->chapter_first + book->chapter_count <= doc->chapter_count);
    uint32_t chapter_index = USFX_INDEX_NONE;
    for (uint32_t index = 0; index < book->chapter_count; index += 1) {
        const usfx_chapter_entry *chapter =
            &doc->chapters[book->chapter_first + index];
        assert(chapter->book_index == book_index);
        if (chapter->number == parts.chapter_number) {
            chapter_index = index;
            break;
        }
    }
    if (chapter_index == USFX_INDEX_NONE) {
        return 0;
    }
    const usfx_chapter_entry *chapter =
        &doc->chapters[book->chapter_first + chapter_index];
    assert(chapter->verse_first + chapter->verse_count <= doc->verse_count);
    if (parts.has_verse) {
        for (uint32_t index = 0; index < chapter->verse_count; index += 1) {
            const usfx_verse_entry *verse =
                &doc->verses[chapter->verse_first + index];
            if (verse->verse == parts.verse_number) {
                *verse_number_out = parts.verse_number;
                break;
            }
        }
    }
    *book_index_out = book_index;
    *chapter_index_out = chapter_index;
    return 1;
}

static const usfx_chapter_entry *usfx_doc_chapter(const usfx_doc *doc,
    uint32_t book_index, uint32_t chapter_index)
{
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    const usfx_book_entry *book = &doc->books[book_index];
    assert(chapter_index < book->chapter_count);
    assert(book->chapter_first + chapter_index < doc->chapter_count);
    return &doc->chapters[book->chapter_first + chapter_index];
}

uint32_t usfx_doc_chapter_count(const usfx_doc *doc, uint32_t book_index)
{
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    return doc->books[book_index].chapter_count;
}

uint32_t usfx_doc_chapter_number(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index)
{
    assert(doc != NULL);
    const usfx_chapter_entry *chapter = usfx_doc_chapter(doc, book_index, chapter_index);
    assert(chapter->book_index < doc->book_count);
    return chapter->number;
}

uint32_t usfx_doc_chapter_records(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index, uint32_t *first_record_out)
{
    assert(doc != NULL);
    assert(first_record_out != NULL);
    const usfx_chapter_entry *chapter = usfx_doc_chapter(doc, book_index, chapter_index);
    assert(chapter->record_end >= chapter->record_offset);
    assert(chapter->record_end <= doc->record_count);
    *first_record_out = chapter->record_offset;
    return chapter->record_end - chapter->record_offset;
}

static const usfx_chapter_entry *usfx_doc_verse_chapter(const usfx_doc *doc,
    uint32_t book_index, uint32_t chapter_index)
{
    assert(doc != NULL);
    const usfx_chapter_entry *chapter = usfx_doc_chapter(doc, book_index, chapter_index);
    assert(chapter->verse_first <= doc->verse_count);
    assert(chapter->verse_first + chapter->verse_count <= doc->verse_count);
    return chapter;
}

uint32_t usfx_doc_verse_count(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index)
{
    assert(doc != NULL);
    const usfx_chapter_entry *chapter = usfx_doc_verse_chapter(doc, book_index,
        chapter_index);
    return chapter->verse_count;
}

uint32_t usfx_doc_verse_number(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index, uint32_t verse_index)
{
    assert(doc != NULL);
    const usfx_chapter_entry *chapter = usfx_doc_verse_chapter(doc, book_index,
        chapter_index);
    assert(verse_index < chapter->verse_count);
    const usfx_verse_entry *verse = &doc->verses[chapter->verse_first + verse_index];
    assert(verse->chapter == chapter->number);
    return verse->verse;
}

uint32_t usfx_doc_language_code(const usfx_doc *doc, uint32_t *offset_bytes_out,
    uint32_t *length_bytes_out)
{
    assert(doc != NULL);
    assert(offset_bytes_out != NULL);
    assert(length_bytes_out != NULL);
    *offset_bytes_out = 0;
    *length_bytes_out = 0;
    for (uint32_t index = 0; index < doc->record_count; index += 1) {
        if (doc->records[index].op != USFX_ELEMENT_LANGUAGECODE) {
            continue;
        }
        for (uint32_t next = index + 1; next < doc->record_count; next += 1) {
            // An empty languageCode has no text record of its own. Stop at its
            // end so a later element's text is never mistaken for the code.
            if (doc->records[next].op == USFX_RECORD_ELEMENT_END
                && doc->records[next].payload == USFX_ELEMENT_LANGUAGECODE) {
                break;
            }
            if (doc->records[next].op != USFX_RECORD_TEXT) {
                continue;
            }
            uint32_t payload = doc->records[next].payload;
            const char *bytes = NULL;
            uint32_t length_bytes = 0;
            usfx_render_text_span(doc, payload, &bytes, &length_bytes);
            assert(bytes != NULL);
            assert(payload + 4u <= doc->pool_length_bytes);
            assert(length_bytes <= doc->pool_length_bytes - (payload + 4u));
            *offset_bytes_out = payload + 4u;
            *length_bytes_out = length_bytes;
            return 1;
        }
        return 0;
    }
    return 0;
}
