// test_stream.c — C test suite for the M2 record stream and BCV index.
//
// GOAL: prove that usfx_compile lowers the tokenizer's events into the exact
// record/pool layout the contract describes, that each structural rule and each
// buffer limit fails with its own code and position, and that the index ranges
// tile a real 19 MB WEB document.
//
// METHODOLOGY: small embedded documents are compiled into fixed buffers and
// compared record-by-record and byte-by-byte. The real fixture is compiled only
// when cache/webbe/eng-webbe_usfx.xml is present; otherwise those tests report
// a skip so a checkout without the cache still builds and runs.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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
    printf("%u tests, %u failures, %u skipped\n", test_count, failure_count, skip_count);
    if (failure_count > 255) {
        failure_count = 255;
    }
    return (int)failure_count;
}

// ---------------------------------------------------------------------------
// Fixed-buffer fixture and assertions.
// ---------------------------------------------------------------------------

#define FIXTURE_RECORDS_MAX 128
#define FIXTURE_POOL_MAX 4096
#define FIXTURE_BOOKS_MAX 8
#define FIXTURE_CHAPTERS_MAX 16
#define FIXTURE_VERSES_MAX 64

typedef struct fixture {
    usfx_record records[FIXTURE_RECORDS_MAX];
    char pool[FIXTURE_POOL_MAX];
    usfx_book_entry books[FIXTURE_BOOKS_MAX];
    usfx_chapter_entry chapters[FIXTURE_CHAPTERS_MAX];
    usfx_verse_entry verses[FIXTURE_VERSES_MAX];
    usfx_compile_buffers buffers;
    usfx_doc doc;
} fixture;

static void fixture_init(fixture *value)
{
    assert(value != NULL);
    memset(value->records, 0, sizeof(value->records));
    memset(value->pool, 0, sizeof(value->pool));
    memset(value->books, 0, sizeof(value->books));
    memset(value->chapters, 0, sizeof(value->chapters));
    memset(value->verses, 0, sizeof(value->verses));
    memset(&value->doc, 0, sizeof(value->doc));
    value->buffers.records = value->records;
    value->buffers.records_capacity = FIXTURE_RECORDS_MAX;
    value->buffers.pool = value->pool;
    value->buffers.pool_capacity_bytes = FIXTURE_POOL_MAX;
    value->buffers.books = value->books;
    value->buffers.books_capacity = FIXTURE_BOOKS_MAX;
    value->buffers.chapters = value->chapters;
    value->buffers.chapters_capacity = FIXTURE_CHAPTERS_MAX;
    value->buffers.verses = value->verses;
    value->buffers.verses_capacity = FIXTURE_VERSES_MAX;
}

static usfx_status fixture_compile(fixture *value, const char *document,
    uint32_t length_bytes, usfx_diag *diag)
{
    assert(value != NULL);
    assert(document != NULL || length_bytes == 0);
    fixture_init(value);
    return usfx_compile(document, length_bytes, &value->buffers, &value->doc, diag);
}

#define COMPILE_LITERAL(value, literal, diag) \
    fixture_compile((value), (literal), (uint32_t)(sizeof(literal) - 1), (diag))

static uint32_t offset_of(const char *document, const char *needle)
{
    assert(document != NULL);
    assert(needle != NULL);
    const char *found = strstr(document, needle);
    assert(found != NULL);
    return (uint32_t)(found - document);
}

static uint32_t pool_u32(const fixture *value, uint32_t offset_bytes)
{
    assert(value != NULL);
    assert(offset_bytes + 4 <= value->doc.pool_length_bytes);
    uint32_t word = 0;
    memcpy(&word, value->doc.pool + offset_bytes, sizeof(word));
    return word;
}

static bool pool_bytes_are(const fixture *value, uint32_t offset_bytes,
    const char *bytes, uint32_t length_bytes)
{
    assert(value != NULL);
    assert(bytes != NULL || length_bytes == 0);
    if (offset_bytes + length_bytes > value->doc.pool_length_bytes) {
        return false;
    }
    return memcmp(value->doc.pool + offset_bytes, bytes, length_bytes) == 0;
}

static bool record_is(const fixture *value, uint32_t index, uint32_t op,
    uint32_t payload)
{
    assert(value != NULL);
    if (index >= value->doc.record_count) {
        return false;
    }
    return value->doc.records[index].op == op
        && value->doc.records[index].payload == payload;
}

// Check a compile against the fixture's current buffer capacities. Tests that
// exercise a tiny capacity call this after fixture_init and after shrinking the
// one buffer under test.
static bool compile_check(fixture *value, const char *document, uint32_t length_bytes,
    usfx_status expected_status, uint32_t expected_element, uint32_t expected_offset)
{
    assert(value != NULL);
    assert(document != NULL);
    usfx_diag diag = {0};
    memset(&value->doc, 0, sizeof(value->doc));
    usfx_status status = usfx_compile(document, length_bytes, &value->buffers,
        &value->doc, &diag);
    if ((uint32_t)status != (uint32_t)expected_status) {
        fprintf(stderr, "FAIL expected status %u, got %u (%s)\n",
            (uint32_t)expected_status, (uint32_t)status, usfx_status_string(status));
        return false;
    }
    if (diag.element != expected_element) {
        fprintf(stderr, "FAIL expected element %u, got %u\n", expected_element, diag.element);
        return false;
    }
    if (diag.byte_offset != expected_offset) {
        fprintf(stderr, "FAIL expected offset %u, got %u\n", expected_offset,
            diag.byte_offset);
        return false;
    }
    if (diag.line < 1 || diag.column < 1) {
        fprintf(stderr, "FAIL diagnostic line/column not 1-based\n");
        return false;
    }
    return true;
}

static bool compile_expect(fixture *value, const char *document, uint32_t length_bytes,
    usfx_status expected_status, uint32_t expected_element, uint32_t expected_offset)
{
    assert(value != NULL);
    fixture_init(value);
    return compile_check(value, document, length_bytes, expected_status,
        expected_element, expected_offset);
}

#define ASSERT_COMPILE_FAILS_AT(value, literal, expected_status, expected_element, needle) \
    ASSERT(compile_expect((value), (literal), (uint32_t)(sizeof(literal) - 1), \
        (expected_status), (expected_element), offset_of((literal), (needle))))

// ---------------------------------------------------------------------------
// Book vocabulary.
// ---------------------------------------------------------------------------

static void test_book_vocabulary(void)
{
    ASSERT_EQ(86u, (uint32_t)USFX_BOOK_COUNT);
    ASSERT_EQ(85u, (uint32_t)USFX_BOOK_OTHER);
    ASSERT(strcmp(usfx_book_name(USFX_BOOK_NONE), "null") == 0);
    ASSERT(strcmp(usfx_book_name(USFX_BOOK_OTHER), "other") == 0);
    ASSERT(strcmp(usfx_book_name(USFX_BOOK_COUNT), "?") == 0);
    ASSERT(strcmp(usfx_book_name(USFX_BOOK_GEN), "GEN") == 0);
    ASSERT(strcmp(usfx_book_name(USFX_BOOK_PS2), "PS2") == 0);

    for (uint32_t book = 1; book < (uint32_t)USFX_BOOK_OTHER; book += 1) {
        const char *code = usfx_book_name(book);
        ASSERT(code != NULL);
        ASSERT_EQ(3u, (uint32_t)strlen(code));
        ASSERT_EQ(book, usfx_book_lookup(code, 3));
    }
    ASSERT_EQ((uint32_t)USFX_BOOK_NONE, usfx_book_lookup("", 0));
    ASSERT_EQ((uint32_t)USFX_BOOK_OTHER, usfx_book_lookup("XYZ", 3));
    ASSERT_EQ((uint32_t)USFX_BOOK_OTHER, usfx_book_lookup("gen", 3));
    ASSERT_EQ((uint32_t)USFX_BOOK_OTHER, usfx_book_lookup("GENX", 4));
    ASSERT_EQ((uint32_t)USFX_BOOK_MAT, usfx_book_lookup("MAT", 3));
    ASSERT_EQ((uint32_t)USFX_BOOK_FRT, usfx_book_lookup("FRT", 3));
    ASSERT_EQ((uint32_t)USFX_BOOK_PS2, usfx_book_lookup("PS2", 3));
    ASSERT_EQ((uint32_t)USFX_BOOK_PSA, usfx_book_lookup("PSA", 3));
}

typedef struct book_code_case {
    const char *code;
    uint32_t book;
} book_code_case;

static const book_code_case deuterocanonical_books[] = {
    { "1ES", USFX_BOOK_1ES },
    { "1MA", USFX_BOOK_1MA },
    { "2ES", USFX_BOOK_2ES },
    { "2MA", USFX_BOOK_2MA },
    { "3MA", USFX_BOOK_3MA },
    { "4MA", USFX_BOOK_4MA },
    { "BAR", USFX_BOOK_BAR },
    { "DAG", USFX_BOOK_DAG },
    { "ESG", USFX_BOOK_ESG },
    { "GLO", USFX_BOOK_GLO },
    { "JDT", USFX_BOOK_JDT },
    { "MAN", USFX_BOOK_MAN },
    { "PS2", USFX_BOOK_PS2 },
    { "SIR", USFX_BOOK_SIR },
    { "TOB", USFX_BOOK_TOB },
    { "WIS", USFX_BOOK_WIS },
};

static void test_book_vocabulary_deuterocanonical(void)
{
    for (uint32_t index = 0;
        index < (uint32_t)(sizeof(deuterocanonical_books) / sizeof(deuterocanonical_books[0]));
        index += 1) {
        ASSERT_EQ(deuterocanonical_books[index].book,
            usfx_book_lookup(deuterocanonical_books[index].code, 3));
        ASSERT(strcmp(usfx_book_name(deuterocanonical_books[index].book),
            deuterocanonical_books[index].code) == 0);
    }
}

// ---------------------------------------------------------------------------
// Exact stream and pool layout.
// ---------------------------------------------------------------------------

static void test_compile_empty_root(void)
{
    fixture value;
    usfx_diag diag = {0};
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, "<usfx/>", &diag));
    ASSERT_EQ(2u, value.doc.record_count);
    ASSERT(record_is(&value, 0, USFX_ELEMENT_USFX, USFX_POOL_OFFSET_NONE));
    ASSERT(record_is(&value, 1, USFX_RECORD_ELEMENT_END, USFX_ELEMENT_USFX));
    ASSERT_EQ(0u, value.doc.pool_length_bytes);
    ASSERT_EQ(0u, value.doc.book_count);
    ASSERT_EQ(0u, value.doc.chapter_count);
    ASSERT_EQ(0u, value.doc.verse_count);
}

static void test_compile_exact_stream(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/>"
        "<v id=\"1\">In</v><v id=\"2\">beginning</v></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    ASSERT_EQ(12u, value.doc.record_count);
    ASSERT(record_is(&value, 0, USFX_ELEMENT_USFX, 0));
    ASSERT(record_is(&value, 1, USFX_ELEMENT_BOOK, 4));
    ASSERT(record_is(&value, 2, USFX_ELEMENT_C, 20));
    ASSERT(record_is(&value, 3, USFX_RECORD_ELEMENT_END, USFX_ELEMENT_C));
    ASSERT(record_is(&value, 4, USFX_ELEMENT_V, 36));
    ASSERT(record_is(&value, 5, USFX_RECORD_TEXT, 52));
    ASSERT(record_is(&value, 6, USFX_RECORD_ELEMENT_END, USFX_ELEMENT_V));
    ASSERT(record_is(&value, 7, USFX_ELEMENT_V, 60));
    ASSERT(record_is(&value, 8, USFX_RECORD_TEXT, 76));
    ASSERT(record_is(&value, 9, USFX_RECORD_ELEMENT_END, USFX_ELEMENT_V));
    ASSERT(record_is(&value, 10, USFX_RECORD_ELEMENT_END, USFX_ELEMENT_BOOK));
    ASSERT(record_is(&value, 11, USFX_RECORD_ELEMENT_END, USFX_ELEMENT_USFX));
    ASSERT_EQ(92u, value.doc.pool_length_bytes);

    // Reserved sentinel word, then the book attribute blob.
    ASSERT(pool_u32(&value, 0) == 0);
    ASSERT_EQ(1u, pool_u32(&value, 4));
    ASSERT_EQ((uint32_t)USFX_ATTRIBUTE_ID, pool_u32(&value, 8));
    ASSERT_EQ(3u, pool_u32(&value, 12));
    ASSERT(pool_bytes_are(&value, 16, "GEN", 3));
    ASSERT_EQ(0u, (uint32_t)(unsigned char)value.doc.pool[19]);
    // Text blob "In" starts at 52 with its length word and padding.
    ASSERT_EQ(2u, pool_u32(&value, 52));
    ASSERT(pool_bytes_are(&value, 56, "In", 2));
    ASSERT_EQ(0u, (uint32_t)(unsigned char)value.doc.pool[58]);
    ASSERT_EQ(0u, (uint32_t)(unsigned char)value.doc.pool[59]);
}

static void test_compile_attribute_blob_layout(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><p sfm=\"a&amp;b\" style=\"mt1\">"
        "x&amp;y</p></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    ASSERT_EQ(5u, value.doc.record_count);
    ASSERT(record_is(&value, 0, USFX_ELEMENT_USFX, 0));
    ASSERT(record_is(&value, 1, USFX_ELEMENT_P, 4));
    ASSERT(record_is(&value, 2, USFX_RECORD_TEXT, 36));
    ASSERT(record_is(&value, 3, USFX_RECORD_ELEMENT_END, USFX_ELEMENT_P));
    ASSERT(record_is(&value, 4, USFX_RECORD_ELEMENT_END, USFX_ELEMENT_USFX));
    ASSERT_EQ(44u, value.doc.pool_length_bytes);

    ASSERT_EQ(2u, pool_u32(&value, 4));
    ASSERT_EQ((uint32_t)USFX_ATTRIBUTE_SFM, pool_u32(&value, 8));
    ASSERT_EQ(7u, pool_u32(&value, 12));
    ASSERT(pool_bytes_are(&value, 16, "a&amp;b", 7));
    ASSERT_EQ(0u, (uint32_t)(unsigned char)value.doc.pool[23]);
    ASSERT_EQ((uint32_t)USFX_ATTRIBUTE_STYLE, pool_u32(&value, 24));
    ASSERT_EQ(3u, pool_u32(&value, 28));
    ASSERT(pool_bytes_are(&value, 32, "mt1", 3));
    ASSERT_EQ(0u, (uint32_t)(unsigned char)value.doc.pool[35]);

    // Attribute values stay raw, while the text event was decoded.
    ASSERT_EQ(3u, pool_u32(&value, 36));
    ASSERT(pool_bytes_are(&value, 40, "x&y", 3));
    ASSERT_EQ(0u, (uint32_t)(unsigned char)value.doc.pool[43]);
}

static void test_compile_skips_empty_text_and_comments(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><!--c--><p><![CDATA[]]></p></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    ASSERT_EQ(4u, value.doc.record_count);
    ASSERT(record_is(&value, 0, USFX_ELEMENT_USFX, 0));
    ASSERT(record_is(&value, 1, USFX_ELEMENT_P, 0));
    ASSERT(record_is(&value, 2, USFX_RECORD_ELEMENT_END, USFX_ELEMENT_P));
    ASSERT(record_is(&value, 3, USFX_RECORD_ELEMENT_END, USFX_ELEMENT_USFX));
    ASSERT_EQ(0u, value.doc.pool_length_bytes);
}

// ---------------------------------------------------------------------------
// Index and query behaviour.
// ---------------------------------------------------------------------------

static void test_compile_index_and_queries(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/>"
        "<v id=\"1\">In</v><v id=\"2\">beginning</v></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    ASSERT_EQ(1u, value.doc.book_count);
    ASSERT_EQ((uint32_t)USFX_BOOK_GEN, usfx_doc_book_id(&value.doc, 0));

    uint32_t code_offset = 0;
    ASSERT_EQ(3u, usfx_doc_book_code(&value.doc, 0, &code_offset));
    ASSERT(pool_bytes_are(&value, code_offset, "GEN", 3));

    ASSERT_EQ(1u, usfx_doc_chapter_count(&value.doc, 0));
    ASSERT_EQ(1u, usfx_doc_chapter_number(&value.doc, 0, 0));
    uint32_t first_record = 0;
    ASSERT_EQ(8u, usfx_doc_chapter_records(&value.doc, 0, 0, &first_record));
    ASSERT_EQ(2u, first_record);
    ASSERT_EQ(2u, usfx_doc_verse_count(&value.doc, 0, 0));
    ASSERT_EQ(1u, usfx_doc_verse_number(&value.doc, 0, 0, 0));
    ASSERT_EQ(2u, usfx_doc_verse_number(&value.doc, 0, 0, 1));
    ASSERT_EQ(16u, value.books[0].code_offset_bytes);
    ASSERT_EQ(1u, value.books[0].record_offset);
    ASSERT_EQ(10u, value.books[0].record_end);
    ASSERT_EQ(2u, value.chapters[0].record_offset);
    ASSERT_EQ(10u, value.chapters[0].record_end);
}

static void test_compile_verse_range_stores_start(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/>"
        "<v id=\"15-16\">x</v></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    ASSERT_EQ(1u, value.doc.verse_count);
    ASSERT_EQ(15u, usfx_doc_verse_number(&value.doc, 0, 0, 0));
    ASSERT_EQ(15u, value.verses[0].verse);
}

static void test_compile_cp_is_a_chapter(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"PSA\"><c id=\"150\"/>"
        "<cp id=\"151\"/><v id=\"1\">x</v></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    ASSERT_EQ(2u, value.doc.chapter_count);
    ASSERT_EQ(150u, usfx_doc_chapter_number(&value.doc, 0, 0));
    ASSERT_EQ(151u, usfx_doc_chapter_number(&value.doc, 0, 1));
    ASSERT_EQ(value.chapters[0].record_end, value.chapters[1].record_offset);
    ASSERT_EQ(value.chapters[1].record_end, value.books[0].record_end);
    ASSERT_EQ(1u, value.doc.verse_count);
    ASSERT_EQ(151u, value.verses[0].chapter);
}

static void assert_index_tiles(const usfx_doc *doc);

static void test_compile_synthesizes_chapterless_books(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] =
        "<usfx>"
        "<book id=\"GEN\"><c id=\"1\"/><v id=\"1\">gen</v></book>"
        "<book id=\"FRT\"><p>front</p></book>"
        "<book id=\"EXO\"><c id=\"1\"/><v id=\"1\">exo</v></book>"
        "</usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    ASSERT_EQ(3u, value.doc.book_count);
    ASSERT_EQ(3u, value.doc.chapter_count);
    ASSERT_EQ(1u, value.books[0].chapter_count);
    ASSERT_EQ(1u, value.books[1].chapter_count);
    ASSERT_EQ(1u, value.books[2].chapter_count);

    ASSERT_EQ(1u, value.chapters[0].number);
    ASSERT_EQ(0u, value.chapters[0].verse_first);
    ASSERT_EQ(1u, value.chapters[0].verse_count);

    ASSERT_EQ(0u, value.chapters[1].number);
    ASSERT_EQ(1u, value.chapters[1].book_index);
    ASSERT_EQ(value.books[1].record_offset + 1u, value.chapters[1].record_offset);
    ASSERT_EQ(value.books[1].record_end, value.chapters[1].record_end);
    ASSERT_EQ(1u, value.chapters[1].verse_first);
    ASSERT_EQ(0u, value.chapters[1].verse_count);

    ASSERT_EQ(1u, value.chapters[2].number);
    ASSERT_EQ(1u, value.chapters[2].verse_first);
    ASSERT_EQ(1u, value.chapters[2].verse_count);

    uint32_t first_record = 0;
    ASSERT_EQ(value.chapters[1].record_end - value.chapters[1].record_offset,
        usfx_doc_chapter_records(&value.doc, 1, 0, &first_record));
    ASSERT_EQ(value.chapters[1].record_offset, first_record);
    assert_index_tiles(&value.doc);
}

// ---------------------------------------------------------------------------
// Structural errors.
// ---------------------------------------------------------------------------

static void test_compile_unknown_book_code_is_other(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"XYZ\"/></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    ASSERT_EQ(1u, value.doc.book_count);
    ASSERT_EQ((uint32_t)USFX_BOOK_OTHER, usfx_doc_book_id(&value.doc, 0));
    uint32_t code_offset = 0;
    ASSERT_EQ(3u, usfx_doc_book_code(&value.doc, 0, &code_offset));
    ASSERT(pool_bytes_are(&value, code_offset, "XYZ", 3));
}

static void test_compile_rejects_root_element(void)
{
    fixture value;
    ASSERT_COMPILE_FAILS_AT(&value, "<book id=\"GEN\"/>", USFX_ERR_ROOT_ELEMENT,
        USFX_ELEMENT_BOOK, "<book");
}

static void test_compile_rejects_book_context(void)
{
    fixture value;
    const char nested[] = "<usfx><book id=\"GEN\"><book id=\"MAT\"/></book></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, nested, USFX_ERR_BOOK_CONTEXT, USFX_ELEMENT_BOOK,
        "<book id=\"MAT\"");
    const char misplaced[] = "<usfx><p><book id=\"GEN\"/></p></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, misplaced, USFX_ERR_BOOK_CONTEXT, USFX_ELEMENT_BOOK,
        "<book id=\"GEN\"");
}

static void test_compile_rejects_book_code(void)
{
    fixture value;
    const char missing[] = "<usfx><book/></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, missing, USFX_ERR_BOOK_CODE, USFX_ELEMENT_BOOK,
        "<book");
    const char lower[] = "<usfx><book id=\"gen\"/></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, lower, USFX_ERR_BOOK_CODE, USFX_ELEMENT_BOOK,
        "<book");
    const char long_code[] = "<usfx><book id=\"GENX\"/></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, long_code, USFX_ERR_BOOK_CODE, USFX_ELEMENT_BOOK,
        "<book");
    const char punctuation[] = "<usfx><book id=\"G-N\"/></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, punctuation, USFX_ERR_BOOK_CODE, USFX_ELEMENT_BOOK,
        "<book");
}

static void test_compile_rejects_chapter_errors(void)
{
    fixture value;
    const char outside[] = "<usfx><c id=\"1\"/></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, outside, USFX_ERR_CHAPTER_CONTEXT, USFX_ELEMENT_C,
        "<c");
    const char missing[] = "<usfx><book id=\"GEN\"><c/></book></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, missing, USFX_ERR_CHAPTER_NUMBER, USFX_ELEMENT_C,
        "<c/>");
    const char range[] = "<usfx><book id=\"GEN\"><c id=\"1-2\"/></book></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, range, USFX_ERR_CHAPTER_NUMBER, USFX_ELEMENT_C,
        "<c id");
    const char empty[] = "<usfx><book id=\"GEN\"><c id=\"\"/></book></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, empty, USFX_ERR_CHAPTER_NUMBER, USFX_ELEMENT_C,
        "<c id");
}

static void test_compile_rejects_verse_errors(void)
{
    fixture value;
    const char outside[] = "<usfx><book id=\"GEN\"><v id=\"1\"/></book></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, outside, USFX_ERR_VERSE_CONTEXT, USFX_ELEMENT_V,
        "<v id");
    const char missing[] = "<usfx><book id=\"GEN\"><c id=\"1\"/><v/></book></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, missing, USFX_ERR_VERSE_NUMBER, USFX_ELEMENT_V,
        "<v/>");
    const char suffix[] = "<usfx><book id=\"GEN\"><c id=\"1\"/><v id=\"15a\"/></book></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, suffix, USFX_ERR_VERSE_NUMBER, USFX_ELEMENT_V,
        "<v id");
    const char open_range[] = "<usfx><book id=\"GEN\"><c id=\"1\"/><v id=\"15-\"/></book></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, open_range, USFX_ERR_VERSE_NUMBER, USFX_ELEMENT_V,
        "<v id");
    const char double_range[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><v id=\"15-16-17\"/></book></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, double_range, USFX_ERR_VERSE_NUMBER,
        USFX_ELEMENT_V, "<v id");
}

static void test_compile_rejects_text_errors(void)
{
    fixture value;
    const char malformed[] = "<usfx><book id=\"GEN\"><c id=\"1\"/><v id=\"1\">"
        "a &bogus; b</v></book></usfx>";
    ASSERT_COMPILE_FAILS_AT(&value, malformed, USFX_ERR_BAD_ENTITY, USFX_ELEMENT_V,
        "&bogus;");
}

// ---------------------------------------------------------------------------
// Buffer overflow. Each tiny capacity must name its own buffer.
// ---------------------------------------------------------------------------

static void test_compile_rejects_record_overflow(void)
{
    fixture value;
    const char document[] = "<usfx><book id=\"GEN\"/></usfx>";
    fixture_init(&value);
    value.buffers.records_capacity = 0;
    ASSERT(compile_check(&value, document, (uint32_t)sizeof(document) - 1,
        USFX_ERR_RECORD_OVERFLOW, USFX_ELEMENT_USFX, 0));

    fixture_init(&value);
    value.buffers.records_capacity = 1;
    ASSERT(compile_check(&value, document, (uint32_t)sizeof(document) - 1,
        USFX_ERR_RECORD_OVERFLOW, USFX_ELEMENT_BOOK, offset_of(document, "<book")));
}

static void test_compile_rejects_pool_overflow(void)
{
    fixture value;
    const char document[] = "<usfx><book id=\"GEN\"/></usfx>";
    fixture_init(&value);
    value.buffers.pool_capacity_bytes = 0;
    ASSERT(compile_check(&value, document, (uint32_t)sizeof(document) - 1,
        USFX_ERR_POOL_OVERFLOW, USFX_ELEMENT_BOOK, offset_of(document, "<book")));

    // Records are reserved before pool blobs, so a full records buffer wins.
    fixture_init(&value);
    value.buffers.records_capacity = 1;
    value.buffers.pool_capacity_bytes = 0;
    ASSERT(compile_check(&value, document, (uint32_t)sizeof(document) - 1,
        USFX_ERR_RECORD_OVERFLOW, USFX_ELEMENT_BOOK, offset_of(document, "<book")));
}

static void test_compile_rejects_index_overflows(void)
{
    fixture value;
    const char book_doc[] = "<usfx><book id=\"GEN\"/></usfx>";
    fixture_init(&value);
    value.buffers.books_capacity = 0;
    ASSERT(compile_check(&value, book_doc, (uint32_t)sizeof(book_doc) - 1,
        USFX_ERR_BOOK_OVERFLOW, USFX_ELEMENT_BOOK, offset_of(book_doc, "<book")));

    const char chapter_doc[] = "<usfx><book id=\"GEN\"><c id=\"1\"/></book></usfx>";
    fixture_init(&value);
    value.buffers.chapters_capacity = 0;
    ASSERT(compile_check(&value, chapter_doc, (uint32_t)sizeof(chapter_doc) - 1,
        USFX_ERR_CHAPTER_OVERFLOW, USFX_ELEMENT_C, offset_of(chapter_doc, "<c")));

    const char chapterless_doc[] =
        "<usfx><book id=\"FRT\"><p>x</p></book></usfx>";
    fixture_init(&value);
    value.buffers.chapters_capacity = 0;
    ASSERT(compile_check(&value, chapterless_doc,
        (uint32_t)sizeof(chapterless_doc) - 1, USFX_ERR_CHAPTER_OVERFLOW,
        USFX_ELEMENT_BOOK, offset_of(chapterless_doc, "</book")));

    const char verse_doc[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><v id=\"1\">x</v></book></usfx>";
    fixture_init(&value);
    value.buffers.verses_capacity = 0;
    ASSERT(compile_check(&value, verse_doc, (uint32_t)sizeof(verse_doc) - 1,
        USFX_ERR_VERSE_OVERFLOW, USFX_ELEMENT_V, offset_of(verse_doc, "<v")));
}

// ---------------------------------------------------------------------------
// Real fixture: compile the WEB British Edition and check global invariants.
// ---------------------------------------------------------------------------

static const char *find_fixture(void)
{
    static const char *const candidates[] = {
        "cache/webbe/eng-webbe_usfx.xml",
        "../cache/webbe/eng-webbe_usfx.xml",
        "../../cache/webbe/eng-webbe_usfx.xml",
    };
    for (uint32_t index = 0; index < (uint32_t)(sizeof(candidates) / sizeof(candidates[0]));
        index += 1) {
        FILE *file = fopen(candidates[index], "rb");
        if (file != NULL) {
            fclose(file);
            return candidates[index];
        }
    }
    return NULL;
}

static bool read_file(const char *path, char **bytes_out, uint32_t *length_out)
{
    assert(path != NULL);
    assert(bytes_out != NULL);
    assert(length_out != NULL);
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    long size = ftell(file);
    if (size <= 0) {
        fclose(file);
        return false;
    }
    if ((uint64_t)size > (uint64_t)USFX_INPUT_BYTES_MAX) {
        fclose(file);
        return false;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    char *bytes = malloc((size_t)size);
    if (bytes == NULL) {
        fclose(file);
        return false;
    }
    size_t read_bytes = fread(bytes, 1, (size_t)size, file);
    fclose(file);
    if (read_bytes != (size_t)size) {
        free(bytes);
        return false;
    }
    *bytes_out = bytes;
    *length_out = (uint32_t)size;
    return true;
}

static void assert_records_balanced(const usfx_doc *doc)
{
    assert(doc != NULL);
    uint32_t depth = 0;
    uint32_t starts = 0;
    uint32_t ends = 0;
    for (uint32_t index = 0; index < doc->record_count; index += 1) {
        uint32_t op = doc->records[index].op;
        if (op == (uint32_t)USFX_RECORD_TEXT) {
            continue;
        }
        if (op == (uint32_t)USFX_RECORD_ELEMENT_END) {
            ASSERT(depth > 0);
            depth -= 1;
            ends += 1;
        } else {
            ASSERT(op >= (uint32_t)USFX_RECORD_ELEMENT_START_MIN);
            ASSERT(op <= (uint32_t)USFX_RECORD_ELEMENT_START_MAX);
            depth += 1;
            starts += 1;
        }
    }
    ASSERT(depth == 0);
    ASSERT(starts == ends);
    ASSERT(doc->record_count > 0);
    ASSERT_EQ((uint32_t)USFX_RECORD_ELEMENT_END,
        doc->records[doc->record_count - 1].op);
    ASSERT_EQ((uint32_t)USFX_ELEMENT_USFX,
        doc->records[doc->record_count - 1].payload);
}

static void assert_index_tiles(const usfx_doc *doc)
{
    assert(doc != NULL);
    uint32_t chapter_first = 0;
    uint32_t verse_first = 0;
    for (uint32_t book_index = 0; book_index < doc->book_count; book_index += 1) {
        const usfx_book_entry *book = &doc->books[book_index];
        ASSERT(book->record_offset < book->record_end);
        ASSERT(book->record_end <= doc->record_count);
        ASSERT(book->chapter_first == chapter_first);
        ASSERT(book->chapter_count > 0);
        uint32_t chapter_end = book->chapter_first + book->chapter_count;
        ASSERT(chapter_end <= doc->chapter_count);
        uint32_t previous_record = book->record_offset;
        for (uint32_t chapter_index = book->chapter_first; chapter_index < chapter_end;
            chapter_index += 1) {
            const usfx_chapter_entry *chapter = &doc->chapters[chapter_index];
            ASSERT(chapter->book_index == book_index);
            ASSERT(chapter->book == book->book);
            ASSERT(chapter->record_offset >= previous_record);
            ASSERT(chapter->record_offset <= chapter->record_end);
            if (chapter->record_offset == chapter->record_end) {
                ASSERT(chapter->number == 0);
            }
            ASSERT(chapter->record_end <= book->record_end);
            ASSERT(chapter->verse_first == verse_first);
            verse_first += chapter->verse_count;
            ASSERT(verse_first <= doc->verse_count);
            uint32_t previous_verse = chapter->record_offset;
            for (uint32_t verse_index = 0; verse_index < chapter->verse_count;
                verse_index += 1) {
                const usfx_verse_entry *verse =
                    &doc->verses[chapter->verse_first + verse_index];
                ASSERT(verse->record_offset >= previous_verse);
                ASSERT(verse->record_offset < chapter->record_end);
                ASSERT(verse->chapter == chapter->number);
                ASSERT(verse->book == book->book);
                previous_verse = verse->record_offset;
            }
            previous_record = chapter->record_end;
        }
        ASSERT(previous_record == book->record_end);
        chapter_first = chapter_end;
    }
    ASSERT(chapter_first == doc->chapter_count);
    ASSERT(verse_first == doc->verse_count);
}

typedef struct real_fixture {
    char *bytes;
    uint32_t length_bytes;
    usfx_record *records;
    char *pool;
    usfx_book_entry *books;
    usfx_chapter_entry *chapters;
    usfx_verse_entry *verses;
    usfx_compile_buffers buffers;
    usfx_doc doc;
} real_fixture;

static void real_fixture_free(real_fixture *value)
{
    assert(value != NULL);
    free(value->records);
    free(value->pool);
    free(value->books);
    free(value->chapters);
    free(value->verses);
    free(value->bytes);
    memset(value, 0, sizeof(value[0]));
}

static bool real_fixture_allocate(real_fixture *value, const char *path)
{
    assert(value != NULL);
    assert(path != NULL);
    memset(value, 0, sizeof(value[0]));
    if (!read_file(path, &value->bytes, &value->length_bytes)) {
        return false;
    }
    uint64_t records_capacity_wide = (uint64_t)value->length_bytes / 2 + 16;
    uint64_t pool_capacity_wide = (uint64_t)value->length_bytes * 2 + 1024;
    if (records_capacity_wide > UINT32_MAX || pool_capacity_wide > UINT32_MAX) {
        real_fixture_free(value);
        return false;
    }
    uint32_t records_capacity = (uint32_t)records_capacity_wide;
    uint32_t pool_capacity = (uint32_t)pool_capacity_wide;
    value->records = malloc((size_t)records_capacity * sizeof(usfx_record));
    value->pool = malloc((size_t)pool_capacity);
    value->books = malloc(256 * sizeof(usfx_book_entry));
    value->chapters = malloc(8192 * sizeof(usfx_chapter_entry));
    value->verses = malloc(131072 * sizeof(usfx_verse_entry));
    if (value->records == NULL || value->pool == NULL || value->books == NULL
        || value->chapters == NULL || value->verses == NULL) {
        real_fixture_free(value);
        return false;
    }
    value->buffers.records = value->records;
    value->buffers.records_capacity = records_capacity;
    value->buffers.pool = value->pool;
    value->buffers.pool_capacity_bytes = pool_capacity;
    value->buffers.books = value->books;
    value->buffers.books_capacity = 256;
    value->buffers.chapters = value->chapters;
    value->buffers.chapters_capacity = 8192;
    value->buffers.verses = value->verses;
    value->buffers.verses_capacity = 131072;
    return true;
}

static void assert_real_fixture(const real_fixture *value)
{
    assert(value != NULL);
    const usfx_doc *doc = &value->doc;
    ASSERT_EQ(83u, doc->book_count);
    // eng-web has two chapter-less books besides the numbered ones; each now
    // contributes a synthesized number-0 chapter entry.
    ASSERT_EQ(1405u, doc->chapter_count);
    ASSERT_EQ(38058u, doc->verse_count);
    ASSERT_EQ((uint32_t)USFX_BOOK_FRT, usfx_doc_book_id(doc, 0));

    bool found_mat = false;
    for (uint32_t book_index = 0; book_index < doc->book_count; book_index += 1) {
        uint32_t code_offset = 0;
        uint32_t code_length = usfx_doc_book_code(doc, book_index, &code_offset);
        ASSERT_EQ(3u, code_length);
        const char *code = doc->pool + code_offset;
        ASSERT(usfx_book_lookup(code, code_length) == doc->books[book_index].book);
        ASSERT(doc->books[book_index].book != (uint32_t)USFX_BOOK_OTHER);
        if (memcmp(code, "MAT", 3) == 0) {
            found_mat = true;
            ASSERT_EQ((uint32_t)USFX_BOOK_MAT, doc->books[book_index].book);
        }
    }
    ASSERT(found_mat);
    for (uint32_t index = 0;
        index < (uint32_t)(sizeof(deuterocanonical_books) / sizeof(deuterocanonical_books[0]));
        index += 1) {
        bool found = false;
        for (uint32_t book_index = 0; book_index < doc->book_count; book_index += 1) {
            uint32_t code_offset = 0;
            ASSERT_EQ(3u, usfx_doc_book_code(doc, book_index, &code_offset));
            if (memcmp(doc->pool + code_offset, deuterocanonical_books[index].code, 3) == 0) {
                found = true;
                ASSERT_EQ(deuterocanonical_books[index].book,
                    doc->books[book_index].book);
                break;
            }
        }
        ASSERT(found);
    }
    assert_records_balanced(doc);
    assert_index_tiles(doc);
}

static void test_compile_real_fixture(void)
{
    const char *path = find_fixture();
    if (path == NULL) {
        SKIP("cache/webbe/eng-webbe_usfx.xml is not present");
    }
    real_fixture value;
    if (!real_fixture_allocate(&value, path)) {
        SKIP("the cached fixture could not be read or allocated");
    }
    usfx_diag diag = {0};
    clock_t start_clock = clock();
    usfx_status status = usfx_compile(value.bytes, value.length_bytes, &value.buffers,
        &value.doc, &diag);
    clock_t end_clock = clock();
    if (status != USFX_OK) {
        fprintf(stderr, "FAIL real fixture compile: %s at %u:%u offset %u (%s)\n",
            usfx_status_string(status), diag.line, diag.column, diag.byte_offset,
            usfx_element_name(diag.element));
        failure_count += 1;
        real_fixture_free(&value);
        return;
    }
    double elapsed_ms = 1000.0 * (double)(end_clock - start_clock)
        / (double)CLOCKS_PER_SEC;
    printf("real fixture: %u input bytes, %u records, %u pool bytes, %.1f ms\n",
        value.length_bytes, value.doc.record_count, value.doc.pool_length_bytes,
        elapsed_ms);
    assert_real_fixture(&value);
    real_fixture_free(&value);
}

static void test_compile_reports_error_positions(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx>\n<book/>\n</usfx>";
    ASSERT_EQ((uint32_t)USFX_ERR_BOOK_CODE,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    ASSERT_EQ((uint32_t)USFX_ELEMENT_BOOK, diag.element);
    ASSERT_EQ(2u, diag.line);
    ASSERT_EQ(1u, diag.column);
    ASSERT_EQ(7u, diag.byte_offset);
    ASSERT_EQ(0u, value.doc.record_count);
}

static void test_language_code(void)
{
    // NULL out-parameters are programmer errors (assert and crash), so they are
    // not exercised here, following this suite's established assert policy.
    fixture value;
    usfx_diag diag = {0};
    const char present[] = "<usfx><languageCode>grc</languageCode>"
        "<book id=\"MAT\"><c id=\"1\"/><p><v id=\"1\"/>logos<ve/></p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, present, &diag));
    uint32_t offset = 99;
    uint32_t length = 99;
    ASSERT_EQ(1u, usfx_doc_language_code(&value.doc, &offset, &length));
    ASSERT_EQ(3u, length);
    ASSERT(pool_bytes_are(&value, offset, "grc", 3));

    const char absent[] = "<usfx><book id=\"MAT\"><c id=\"1\"/></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, absent, &diag));
    offset = 99;
    length = 99;
    ASSERT_EQ(0u, usfx_doc_language_code(&value.doc, &offset, &length));
    ASSERT_EQ(0u, offset);
    ASSERT_EQ(0u, length);

    const char empty[] = "<usfx><languageCode></languageCode></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, empty, &diag));
    offset = 99;
    length = 99;
    ASSERT_EQ(0u, usfx_doc_language_code(&value.doc, &offset, &length));
    ASSERT_EQ(0u, offset);
    ASSERT_EQ(0u, length);
}

// An empty languageCode has no text record, so a query must not walk forward
// into the first paragraph and report that text as the document language.
static void test_empty_language_code_ignores_later_text(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char self_closed[] = "<usfx><languageCode/>"
        "<book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>downstream</p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)COMPILE_LITERAL(&value, self_closed, &diag));
    uint32_t offset = 99;
    uint32_t length = 99;
    ASSERT_EQ(0u, usfx_doc_language_code(&value.doc, &offset, &length));
    ASSERT_EQ(0u, offset);
    ASSERT_EQ(0u, length);

    const char explicit_empty[] = "<usfx><languageCode></languageCode>"
        "<book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>downstream</p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, explicit_empty, &diag));
    offset = 99;
    length = 99;
    ASSERT_EQ(0u, usfx_doc_language_code(&value.doc, &offset, &length));
    ASSERT_EQ(0u, offset);
    ASSERT_EQ(0u, length);
}

static uint32_t count_in_range(const char *bytes, uint32_t length_bytes,
    const char *needle)
{
    assert(bytes != NULL);
    assert(needle != NULL);
    uint32_t needle_length = (uint32_t)strlen(needle);
    uint32_t count = 0;
    for (uint32_t index = 0; index + needle_length <= length_bytes; index += 1) {
        if (memcmp(bytes + index, needle, needle_length) == 0) {
            count += 1;
        }
    }
    return count;
}

// Gate the generated Hebrew fixture against the real engine before any slot
// work: this is the only proof that TAHOT's tags and UTF-8 survive our parser.
static void test_compile_hebrew_fixture(void)
{
    const char path[] = "cache/hebrew/hboMT_usfx.xml";
    real_fixture value;
    if (!real_fixture_allocate(&value, path)) {
        SKIP("cache/hebrew/hboMT_usfx.xml is not present");
    }
    usfx_diag diag = {0};
    usfx_status status = usfx_compile(value.bytes, value.length_bytes,
        &value.buffers, &value.doc, &diag);
    if (status != USFX_OK) {
        fprintf(stderr, "FAIL Hebrew compile: %s at %u:%u offset %u\n",
            usfx_status_string(status), diag.line, diag.column, diag.byte_offset);
        failure_count += 1;
        real_fixture_free(&value);
        return;
    }
    printf("Hebrew fixture: %u input bytes, %u records, %u pool bytes\n",
        value.length_bytes, value.doc.record_count, value.doc.pool_length_bytes);
    ASSERT_EQ(39u, value.doc.book_count);
    uint32_t gen = usfx_doc_book_index_of_code(&value.doc, "GEN", 3);
    ASSERT_EQ(0u, gen);
    const uint32_t capacity = 4u * 1024u * 1024u;
    char *html = malloc(capacity);
    ASSERT(html != NULL);
    uint32_t length = 0;
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)usfx_render_html(&value.doc, gen, 0,
        html, capacity, &length, &diag));
    ASSERT(strstr(html, "data-s=\"H0776\"") != NULL);
    // TAHOT's first word with clitic separators removed; cantillation stays.
    ASSERT(strstr(html, "בְּרֵאשִׁ֖ית") != NULL);
    // Verse milestones are suppressed in HTML; the verse SPAN is the anchor.
    const char *verse = strstr(html, "id=\"V-GEN-1-1\"");
    ASSERT(verse != NULL);
    const char *end = strstr(verse, "id=\"V-GEN-1-2\"");
    ASSERT(end != NULL && end > verse);
    ASSERT_EQ(7u, count_in_range(verse, (uint32_t)(end - verse), "class=\"w\""));
    free(html);
    real_fixture_free(&value);
}

// eBible's KJV fixture starts with a UTF-8 BOM; the declaration parser must
// consume it instead of reporting the prolog as bare text.
static void test_bom_declaration(void)
{
    static const char body[] =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>word<ve/></p></book></usfx>";
    char document[sizeof(body) + 3];
    memset(document, 0, sizeof(document));
    document[0] = (char)0xEF;
    document[1] = (char)0xBB;
    document[2] = (char)0xBF;
    memcpy(document + 3, body, sizeof(body));
    fixture value;
    usfx_diag diag = {0};
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)fixture_compile(&value, document,
            3u + (uint32_t)(sizeof(body) - 1), &diag));
    ASSERT_EQ(1u, value.doc.book_count);
}

static void test_book_testament(void)
{
    static const struct {
        const char *code;
        uint32_t expected;
    } cases[] = {
        { "MAT", 1u }, { "REV", 1u }, { "ACT", 1u }, { "JHN", 1u },
        { "GEN", 0u }, { "MAL", 0u }, { "PSA", 0u },
        { "TOB", 2u }, { "FRT", 2u }, { "GLO", 2u },
        { "ZZZ", 2u }, { "xyz", 2u },
    };
    for (uint32_t index = 0; index < sizeof(cases) / sizeof(cases[0]); index += 1) {
        uint32_t book = usfx_book_lookup(cases[index].code, 3);
        ASSERT_EQ(cases[index].expected, usfx_book_testament(book));
    }
    ASSERT_EQ(2u, usfx_book_testament(USFX_BOOK_NONE));
    ASSERT_EQ(2u, usfx_book_testament(USFX_BOOK_OTHER));
}

// Test registry.
typedef void (*test_function)(void);

static const test_function tests[] = {
    test_book_vocabulary,
    test_book_vocabulary_deuterocanonical,
    test_compile_empty_root,
    test_compile_exact_stream,
    test_compile_attribute_blob_layout,
    test_compile_skips_empty_text_and_comments,
    test_compile_unknown_book_code_is_other,
    test_compile_index_and_queries,
    test_compile_verse_range_stores_start,
    test_compile_cp_is_a_chapter,
    test_compile_synthesizes_chapterless_books,
    test_compile_rejects_root_element,
    test_compile_rejects_book_context,
    test_compile_rejects_book_code,
    test_compile_rejects_chapter_errors,
    test_compile_rejects_verse_errors,
    test_compile_rejects_text_errors,
    test_compile_rejects_record_overflow,
    test_compile_rejects_pool_overflow,
    test_compile_rejects_index_overflows,
    test_compile_reports_error_positions,
    test_compile_real_fixture,
    test_language_code,
    test_empty_language_code_ignores_later_text,
    test_book_testament,
    test_bom_declaration,
    test_compile_hebrew_fixture,
};

static void run_all_tests(void)
{
    test_count = (uint32_t)(sizeof(tests) / sizeof(tests[0]));
    for (uint32_t index = 0; index < test_count; index += 1) {
        tests[index]();
    }
}
