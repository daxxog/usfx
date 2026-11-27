// test_search.c — the M5 search engine: flattening, matching, excerpts, limits.
//
// These tests drive the public search API with compiled documents rather than
// reaching into search.c, so they prove the contract the wasm wrapper uses:
// scripture-only text, ASCII folding, whitespace collapse, non-overlapping
// matches, document-order hits, UTF-8-safe excerpts, and precise overflow.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t failure_count = 0;
static uint32_t test_count = 0;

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

#define FIXTURE_RECORDS_MAX 8192
#define FIXTURE_POOL_MAX 65536
#define FIXTURE_BOOKS_MAX 16
#define FIXTURE_CHAPTERS_MAX 32
#define FIXTURE_VERSES_MAX 128

typedef struct fixture {
    usfx_record records[FIXTURE_RECORDS_MAX];
    char pool[FIXTURE_POOL_MAX];
    usfx_book_entry books[FIXTURE_BOOKS_MAX];
    usfx_chapter_entry chapters[FIXTURE_CHAPTERS_MAX];
    usfx_verse_entry verses[FIXTURE_VERSES_MAX];
    usfx_compile_buffers buffers;
    usfx_doc doc;
    usfx_search_hit hits[16];
    char output[32768];
} fixture;

static fixture sample;

static void fixture_init(fixture *value)
{
    assert(value != NULL);
    memset(value->records, 0, sizeof(value->records));
    memset(value->pool, 0, sizeof(value->pool));
    memset(value->books, 0, sizeof(value->books));
    memset(value->chapters, 0, sizeof(value->chapters));
    memset(value->verses, 0, sizeof(value->verses));
    memset(&value->doc, 0, sizeof(value->doc));
    memset(value->hits, 0, sizeof(value->hits));
    memset(value->output, 0, sizeof(value->output));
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

static bool fixture_compile(fixture *value, const char *document,
    uint32_t length_bytes)
{
    assert(value != NULL);
    assert(document != NULL || length_bytes == 0);
    fixture_init(value);
    usfx_diag diag = {0};
    usfx_status status = usfx_compile(document, length_bytes, &value->buffers,
        &value->doc, &diag);
    if (status != USFX_OK) {
        fprintf(stderr, "compile failed: %s at %u:%u\n",
            usfx_status_string(status), diag.line, diag.column);
    }
    return status == USFX_OK;
}

#define COMPILE(value, literal) \
    fixture_compile((value), (literal), (uint32_t)(sizeof(literal) - 1))

static bool search(fixture *value, const char *query, uint32_t capacity,
    uint32_t *count_out, uint32_t *truncated_out)
{
    assert(value != NULL);
    assert(count_out != NULL);
    assert(truncated_out != NULL);
    uint32_t query_length = (uint32_t)strlen(query);
    return usfx_search(&value->doc, query, query_length, value->hits, capacity,
        count_out, truncated_out, NULL) == USFX_OK;
}

static bool valid_utf8(const char *bytes, uint32_t length_bytes)
{
    assert(bytes != NULL || length_bytes == 0);
    uint32_t index = 0;
    while (index < length_bytes) {
        unsigned char lead = (unsigned char)bytes[index];
        uint32_t continuations = 0;
        if (lead < 0x80u) {
            continuations = 0;
        } else if ((lead & 0xE0u) == 0xC0u) {
            continuations = 1;
        } else if ((lead & 0xF0u) == 0xE0u) {
            continuations = 2;
        } else if ((lead & 0xF8u) == 0xF0u) {
            continuations = 3;
        } else {
            return false;
        }
        index += 1;
        if (continuations > length_bytes - index) {
            return false;
        }
        for (uint32_t inner = 0; inner < continuations; inner += 1) {
            if (((unsigned char)bytes[index] & 0xC0u) != 0x80u) {
                return false;
            }
            index += 1;
        }
    }
    return true;
}

static void test_fold_and_whitespace(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>the KINGDOM\n"
        "   of heaven<ve/></p></book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT(search(&sample, " kingdom\t of ", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(0u, truncated);
    ASSERT_EQ(0u, sample.hits[0].book_index);
    ASSERT_EQ(0u, sample.hits[0].chapter_index);
    ASSERT_EQ(1u, sample.hits[0].verse_number);
    ASSERT_EQ(4u, sample.hits[0].match_offset_bytes);
    ASSERT_EQ(10u, sample.hits[0].match_length_bytes);
    ASSERT_EQ(21u, sample.hits[0].excerpt_length_bytes);
    ASSERT(memcmp(sample.hits[0].excerpt + 4, "KINGDOM of", 10) == 0);
}


static void test_flatten_across_word_markup(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>"
        "kingdom<w> of</w> heaven<ve/></p></book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT(search(&sample, "kingdom of", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(0u, truncated);
    ASSERT_EQ(10u, sample.hits[0].match_length_bytes);
}

static void test_non_overlapping_matches(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>aaaaaa<ve/>"
        "<v id=\"2\"/>ababa<ve/></p></book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT(search(&sample, "aa", 16, &count, &truncated));
    ASSERT_EQ(3u, count);
    ASSERT_EQ(0u, truncated);
    ASSERT_EQ(4u, sample.hits[2].match_offset_bytes);
    ASSERT(search(&sample, "aba", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(0u, truncated);
}

static void test_scripture_only(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/>"
        "<p>outside kingdom <v id=\"1\"/>inside one<ve/> outside two</p>"
        "<p><v id=\"2\"/>alpha <f caller=\"+\"><ft>note kingdom</ft></f> beta "
        "<rem>rem kingdom</rem> gamma <sidebar>side kingdom</sidebar> delta "
        "<fig><caption>cap kingdom</caption></fig> epsilon<ve/></p>"
        "<p><v id=\"3\"/>plain kingdom text<ve/></p>"
        "</book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT(search(&sample, "kingdom", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(3u, sample.hits[0].verse_number);
    ASSERT(search(&sample, "outside", 16, &count, &truncated));
    ASSERT_EQ(0u, count);
    ASSERT(search(&sample, "1", 16, &count, &truncated));
    ASSERT_EQ(0u, count);
}

static void test_document_order_and_truncation(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>light<ve/>"
        "<v id=\"2\"/>light<ve/></p><c id=\"2\"/><p><v id=\"1\"/>light<ve/>"
        "</p></book><book id=\"EXO\"><c id=\"1\"/><p><v id=\"1\"/>light<ve/>"
        "</p></book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT(search(&sample, "light", 16, &count, &truncated));
    ASSERT_EQ(4u, count);
    ASSERT_EQ(0u, truncated);
    ASSERT_EQ(0u, sample.hits[0].book_index);
    ASSERT_EQ(0u, sample.hits[0].chapter_index);
    ASSERT_EQ(1u, sample.hits[0].verse_number);
    ASSERT_EQ(2u, sample.hits[1].verse_number);
    ASSERT_EQ(1u, sample.hits[2].chapter_index);
    ASSERT_EQ(1u, sample.hits[3].book_index);
    ASSERT(search(&sample, "light", 2, &count, &truncated));
    ASSERT_EQ(2u, count);
    ASSERT_EQ(1u, truncated);
    ASSERT(search(&sample, "light", 0, &count, &truncated));
    ASSERT_EQ(0u, count);
    ASSERT_EQ(1u, truncated);
    ASSERT(search(&sample, "absent", 16, &count, &truncated));
    ASSERT_EQ(0u, count);
    ASSERT_EQ(0u, truncated);
}

static void test_excerpt_utf8_and_ellipses(void)
{
    char document[4096];
    uint32_t offset = (uint32_t)snprintf(document, sizeof(document),
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>");
    for (uint32_t index = 0; index < 50; index += 1) {
        document[offset] = (char)0xC3;
        document[offset + 1] = (char)0xA9;
        offset += 2;
    }
    offset += (uint32_t)snprintf(document + offset, sizeof(document) - offset,
        "needle");
    for (uint32_t index = 0; index < 100; index += 1) {
        document[offset] = 'x';
        offset += 1;
    }
    offset += (uint32_t)snprintf(document + offset, sizeof(document) - offset,
        "<ve/></p></book></usfx>");
    ASSERT(offset < sizeof(document));
    ASSERT(fixture_compile(&sample, document, offset));

    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT(search(&sample, "needle", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT(sample.hits[0].excerpt_length_bytes <= USFX_SEARCH_EXCERPT_BYTES_MAX);
    ASSERT(valid_utf8(sample.hits[0].excerpt,
        sample.hits[0].excerpt_length_bytes));
    ASSERT_EQ(32u, sample.hits[0].match_offset_bytes);
    ASSERT(memcmp(sample.hits[0].excerpt + 32, "needle", 6) == 0);
    ASSERT((sample.hits[0].flags & USFX_SEARCH_HIT_LEADING_ELLIPSIS) != 0);
    ASSERT((sample.hits[0].flags & USFX_SEARCH_HIT_TRAILING_ELLIPSIS) == 0);
}

static void test_empty_and_long_queries(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>text<ve/></p>"
        "</book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t count = 99;
    uint32_t truncated = 99;
    usfx_diag diag = {0};
    ASSERT_EQ(USFX_OK, usfx_search(&sample.doc, NULL, 0, sample.hits, 16,
        &count, &truncated, &diag));
    ASSERT_EQ(0u, count);
    ASSERT_EQ(0u, truncated);
    ASSERT_EQ(USFX_OK, usfx_search(&sample.doc, " \t\n", 3, sample.hits, 16,
        &count, &truncated, &diag));
    ASSERT_EQ(0u, count);

    char query[USFX_SEARCH_QUERY_BYTES_MAX + 1];
    memset(query, 'a', sizeof(query));
    count = 99;
    truncated = 99;
    ASSERT_EQ(USFX_ERR_SEARCH_QUERY_TOO_LONG,
        usfx_search(&sample.doc, query, (uint32_t)sizeof(query), sample.hits, 16,
            &count, &truncated, &diag));
    ASSERT_EQ(0u, count);
    ASSERT_EQ(0u, truncated);
    ASSERT_EQ(0u, diag.byte_offset);
    ASSERT_EQ(USFX_ELEMENT_NONE, diag.element);
}

static void test_verse_overflow(void)
{
    static char document[49152];
    uint32_t offset = (uint32_t)snprintf(document, sizeof(document),
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>");
    for (uint32_t index = 0; index < 1700; index += 1) {
        offset += (uint32_t)snprintf(document + offset, sizeof(document) - offset,
            "<w>abcdefghij</w>");
    }
    offset += (uint32_t)snprintf(document + offset, sizeof(document) - offset,
        "<ve/></p></book></usfx>");
    ASSERT(offset < sizeof(document));
    ASSERT(fixture_compile(&sample, document, offset));

    uint32_t count = 99;
    uint32_t truncated = 99;
    usfx_diag diag = {0};
    ASSERT_EQ(USFX_ERR_SEARCH_VERSE_OVERFLOW,
        usfx_search(&sample.doc, "a", 1, sample.hits, 16, &count, &truncated,
            &diag));
    ASSERT_EQ(0u, count);
    ASSERT_EQ(0u, truncated);
    ASSERT_EQ(USFX_ELEMENT_V, diag.element);
    ASSERT(diag.byte_offset > 0);
}

static void test_strong_mode(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p>"
        "<v id=\"1\"/><w s=\"H2222\">first</w> plain "
        "<w s=\"H2222\">water</w><ve/>"
        "<v id=\"2\"/><w s=\"H3333\"></w><w s=\"H3333\">water</w><ve/>"
        "<v id=\"3\"/><w s=\"G0026\">agapao</w><ve/>"
        "<v id=\"4\"/><w s=\"H4444\">outer <f><w s=\"H4444\">note</w></f> end</w><ve/>"
        "</p></book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT(search(&sample, "H2222", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(1u, sample.hits[0].verse_number);
    ASSERT_EQ(5u, sample.hits[0].match_length_bytes);
    ASSERT(memcmp(sample.hits[0].excerpt + sample.hits[0].match_offset_bytes,
        "first", 5) == 0);
    ASSERT(search(&sample, "H3333", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(2u, sample.hits[0].verse_number);
    ASSERT(memcmp(sample.hits[0].excerpt + sample.hits[0].match_offset_bytes,
        "water", 5) == 0);
    ASSERT(search(&sample, "H4444", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(4u, sample.hits[0].verse_number);
    ASSERT_EQ(9u, sample.hits[0].match_length_bytes);
    ASSERT(search(&sample, "h2222", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT(search(&sample, "H02222", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT(search(&sample, "G26", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(3u, sample.hits[0].verse_number);
    ASSERT(search(&sample, "H2222", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(1u, sample.hits[0].verse_number);
    ASSERT(search(&sample, "H222A", 16, &count, &truncated));
    ASSERT_EQ(0u, count);
    ASSERT(search(&sample, "H 222", 16, &count, &truncated));
    ASSERT_EQ(0u, count);
    ASSERT(search(&sample, "X222", 16, &count, &truncated));
    ASSERT_EQ(0u, count);
    ASSERT(search(&sample, "222H", 16, &count, &truncated));
    ASSERT_EQ(0u, count);
    ASSERT(search(&sample, "", 16, &count, &truncated));
    ASSERT_EQ(0u, count);
    ASSERT(search(&sample, "H99999999999999999999", 16, &count, &truncated));
    ASSERT_EQ(0u, count);
}

static const char *find_real_fixture(void)
{
    static const char *const candidates[] = {
        "cache/web/eng-web_usfx.xml",
        "../cache/web/eng-web_usfx.xml",
        "../../cache/web/eng-web_usfx.xml",
    };
    for (uint32_t index = 0;
        index < (uint32_t)(sizeof(candidates) / sizeof(candidates[0]));
        index += 1) {
        FILE *file = fopen(candidates[index], "rb");
        if (file != NULL) {
            fclose(file);
            return candidates[index];
        }
    }
    return NULL;
}

static uint8_t *read_real_fixture(const char *path, uint32_t *length_out)
{
    assert(path != NULL);
    assert(length_out != NULL);
    FILE *file = fopen(path, "rb");
    if (file == NULL) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return NULL; }
    long length = ftell(file);
    if (length <= 0 || (uint64_t)length > UINT32_MAX) { fclose(file); return NULL; }
    if (fseek(file, 0, SEEK_SET) != 0) { fclose(file); return NULL; }
    uint8_t *bytes = malloc((size_t)length);
    if (bytes == NULL) { fclose(file); return NULL; }
    if (fread(bytes, 1, (size_t)length, file) != (size_t)length) {
        free(bytes); fclose(file); return NULL;
    }
    fclose(file);
    *length_out = (uint32_t)length;
    return bytes;
}

static void test_strong_mode_real_fixture(void)
{
    const char *path = find_real_fixture();
    if (path == NULL) { fprintf(stderr, "SKIP real fixture\n"); return; }
    uint32_t input_length = 0;
    uint8_t *input = read_real_fixture(path, &input_length);
    if (input == NULL) { fprintf(stderr, "SKIP real fixture read\n"); return; }
    const uint32_t records_capacity = 4u * 1024u * 1024u;
    const uint32_t pool_capacity = 40u * 1024u * 1024u;
    usfx_record *records = malloc((size_t)records_capacity * sizeof(*records));
    char *pool = malloc(pool_capacity);
    usfx_book_entry *books = malloc(256u * sizeof(*books));
    usfx_chapter_entry *chapters = malloc(4096u * sizeof(*chapters));
    usfx_verse_entry *verses = malloc(65536u * sizeof(*verses));
    ASSERT(records != NULL && pool != NULL && books != NULL
        && chapters != NULL && verses != NULL);
    usfx_compile_buffers buffers = {
        records, records_capacity, pool, pool_capacity, books, 256u,
        chapters, 4096u, verses, 65536u,
    };
    usfx_doc doc = {0};
    usfx_diag diag = {0};
    usfx_status status = usfx_compile((const char *)input, input_length,
        &buffers, &doc, &diag);
    ASSERT_EQ(USFX_OK, status);
    uint32_t psa = USFX_INDEX_NONE;
    for (uint32_t index = 0; index < doc.book_count; index += 1) {
        uint32_t code_offset = 0;
        uint32_t code_length = usfx_doc_book_code(&doc, index, &code_offset);
        if (code_length == 3 && memcmp(doc.pool + code_offset, "PSA", 3) == 0) {
            psa = index;
            break;
        }
    }
    ASSERT(psa != USFX_INDEX_NONE);
    usfx_search_hit *hits = malloc(16u * sizeof(*hits));
    ASSERT(hits != NULL);
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT_EQ(USFX_OK, usfx_search(&doc, "H2222", 5, hits, 16, &count,
        &truncated, NULL));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(psa, hits[0].book_index);
    ASSERT_EQ(72u, usfx_doc_chapter_number(&doc, hits[0].book_index,
        hits[0].chapter_index));
    ASSERT_EQ(6u, hits[0].verse_number);
    ASSERT(hits[0].match_length_bytes == 5);
    ASSERT(memcmp(hits[0].excerpt + hits[0].match_offset_bytes, "water", 5) == 0);
    // eng-web's Greek tags start at G1000; G26 (agapao) is not present in this
    // fixture. G5368 is the tagged love-word code, so it proves Greek mode
    // without asserting a number the source never uses.
    ASSERT_EQ(USFX_OK, usfx_search(&doc, "G5368", 5, hits, 16, &count,
        &truncated, NULL));
    ASSERT(count >= 1u);
    free(hits);
    free(records); free(pool); free(books); free(chapters); free(verses);
    free(input);
}

static void test_range_verse_number(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"15-16\"/>word<ve/></p>"
        "</book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT(search(&sample, "word", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(15u, sample.hits[0].verse_number);
}

static void test_display_names(void)
{
    ASSERT(strcmp(usfx_book_display_name(USFX_BOOK_GEN), "Genesis") == 0);
    ASSERT(strcmp(usfx_book_display_name(USFX_BOOK_1CO), "1 Corinthians") == 0);
    ASSERT(strcmp(usfx_book_display_name(USFX_BOOK_PSA), "Psalms") == 0);
    ASSERT(strcmp(usfx_book_display_name(USFX_BOOK_OTHER), "Other") == 0);
    ASSERT(strcmp(usfx_book_display_name(USFX_BOOK_COUNT), "?") == 0);
}

typedef void (*test_function)(void);

static const test_function tests[] = {
    test_fold_and_whitespace,
    test_flatten_across_word_markup,
    test_non_overlapping_matches,
    test_scripture_only,
    test_document_order_and_truncation,
    test_excerpt_utf8_and_ellipses,
    test_empty_and_long_queries,
    test_verse_overflow,
    test_range_verse_number,
    test_strong_mode,
    test_strong_mode_real_fixture,
    test_display_names,
};

static void run_all_tests(void)
{
    test_count = (uint32_t)(sizeof(tests) / sizeof(tests[0]));
    for (uint32_t index = 0; index < test_count; index += 1) {
        tests[index]();
    }
}
