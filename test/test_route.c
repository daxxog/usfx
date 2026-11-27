// test_route.c — native coverage for the hash grammar owned by usfx_route.
//
// The JS caller is deliberately not part of these tests: VIEW clamps, reference
// resolution, Strong's shape detection, and text-search fallbacks are all pure
// C decisions here. Uses a small mixed GEN/ROM document so reference resolution
// exercises a real book/chapter/verse scan.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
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

#define FIXTURE_RECORDS_MAX 1024
#define FIXTURE_POOL_MAX 16384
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

static uint32_t last_route_search_offset;

static usfx_route_kind route_text(uint32_t *book, uint32_t *chapter,
    uint32_t *verse, uint32_t *offset, uint32_t *length, const char *hash)
{
    assert(book != NULL);
    assert(chapter != NULL);
    assert(verse != NULL);
    assert(offset != NULL);
    assert(length != NULL);
    assert(hash != NULL);
    // usfx_route decodes in place; literals live in read-only storage in this
    // test binary, so every grammar call gets a writable copy.
    char buffer[256];
    uint32_t hash_length = (uint32_t)strlen(hash);
    assert(hash_length < sizeof(buffer));
    memcpy(buffer, hash, hash_length + 1);
    return usfx_route(&sample.doc, buffer, hash_length, book, chapter, verse,
        offset, length, &last_route_search_offset);
}

static void test_route_default(void)
{
    uint32_t book = 99, chapter = 99, verse = 99, offset = 99, length = 99;
    uint32_t search_offset = 99;
    ASSERT_EQ(USFX_ROUTE_DEFAULT, usfx_route(&sample.doc, NULL, 0, &book,
        &chapter, &verse, &offset, &length, &search_offset));
    ASSERT_EQ(0u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(0u, verse);
    ASSERT_EQ(0u, offset);
    ASSERT_EQ(0u, length);
}

static void test_route_view_and_clamps(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>one<ve/>"
        "<v id=\"2\"/>two<ve/><v id=\"15-16\"/>range<ve/></p>"
        "<c id=\"2\"/><p><v id=\"1\"/>three<ve/></p></book>"
        "<book id=\"ROM\"><c id=\"14\"/><p><v id=\"24\"/>rom<ve/></p>"
        "</book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t book = 99, chapter = 99, verse = 99, offset = 99, length = 99;
    ASSERT_EQ(USFX_ROUTE_VIEW, route_text(&book, &chapter, &verse, &offset,
        &length, "b=0"));
    ASSERT_EQ(0u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(0u, verse);
    ASSERT_EQ(0u, offset);
    ASSERT_EQ(0u, length);

    route_text(&book, &chapter, &verse, &offset, &length, "b=0&c=1&v=1");
    ASSERT_EQ(0u, book);
    ASSERT_EQ(1u, chapter);
    ASSERT_EQ(1u, verse);
    route_text(&book, &chapter, &verse, &offset, &length, "b=0&c=0&v=15");
    ASSERT_EQ(0u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(15u, verse);
    route_text(&book, &chapter, &verse, &offset, &length, "b=0&c=0&v=16");
    ASSERT_EQ(0u, verse);
    route_text(&book, &chapter, &verse, &offset, &length, "b=0&c=0&v=99");
    ASSERT_EQ(0u, verse);
    route_text(&book, &chapter, &verse, &offset, &length, "b=0&c=99");
    ASSERT_EQ(0u, book);
    ASSERT_EQ(0u, chapter);
    route_text(&book, &chapter, &verse, &offset, &length, "b=99&c=0");
    ASSERT_EQ(0u, book);
    ASSERT_EQ(0u, chapter);
    route_text(&book, &chapter, &verse, &offset, &length, "b=1");
    ASSERT_EQ(1u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(0u, verse);
    route_text(&book, &chapter, &verse, &offset, &length, "b=x&c=y&v=z");
    ASSERT_EQ(0u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(0u, verse);
    route_text(&book, &chapter, &verse, &offset, &length, "b=0&c=1&unknown=3.4");
    ASSERT_EQ(0u, book);
    ASSERT_EQ(1u, chapter);
    route_text(&book, &chapter, &verse, &offset, &length, "b=0&b=1");
    ASSERT_EQ(0u, book);
}

static void test_route_search_shapes(void)
{
    uint32_t book = 99, chapter = 99, verse = 99, offset = 99, length = 99;
    static const char *const searches[] = {
        "H2222", "h2222", "G26", "H222A", "H 222", "X222", "222H", "H",
        "zzz", "ROM", "ROM.14x24",
    };
    for (uint32_t index = 0;
        index < (uint32_t)(sizeof(searches) / sizeof(searches[0])); index += 1) {
        ASSERT_EQ(USFX_ROUTE_SEARCH, route_text(&book, &chapter, &verse,
            &offset, &length, searches[index]));
        ASSERT_EQ(0u, book);
        ASSERT_EQ(0u, chapter);
        ASSERT_EQ(0u, verse);
        ASSERT_EQ(0u, offset);
        ASSERT_EQ((uint32_t)strlen(searches[index]), length);
    }
}

static void test_route_percent_decoding(void)
{
    uint32_t book = 99, chapter = 99, verse = 99, offset = 99, length = 99;
    uint32_t search_offset = 99;
    char phrase[] = "kingdom%20of";
    ASSERT_EQ(USFX_ROUTE_SEARCH, usfx_route(&sample.doc, phrase,
        (uint32_t)strlen(phrase), &book, &chapter, &verse, &offset, &length, &search_offset));
    ASSERT_EQ(10u, length);
    ASSERT(memcmp(phrase, "kingdom of", 10) == 0);

    char bad[] = "%zz";
    ASSERT_EQ(USFX_ROUTE_SEARCH, usfx_route(&sample.doc, bad, 3, &book,
        &chapter, &verse, &offset, &length, &search_offset));
    ASSERT_EQ(3u, length);
    ASSERT(memcmp(bad, "%zz", 3) == 0);
    char trailing[] = "abc%";
    ASSERT_EQ(USFX_ROUTE_SEARCH, usfx_route(&sample.doc, trailing, 4, &book,
        &chapter, &verse, &offset, &length, &search_offset));
    ASSERT_EQ(4u, length);
    ASSERT(memcmp(trailing, "abc%", 4) == 0);
    char encoded[] = "%41";
    ASSERT_EQ(USFX_ROUTE_SEARCH, usfx_route(&sample.doc, encoded, 3, &book,
        &chapter, &verse, &offset, &length, &search_offset));
    ASSERT_EQ(1u, length);
    ASSERT(memcmp(encoded, "A", 1) == 0);
    char strong[] = "H2222";
    ASSERT_EQ(USFX_ROUTE_SEARCH, usfx_route(&sample.doc, strong, 5, &book,
        &chapter, &verse, &offset, &length, &search_offset));
    ASSERT_EQ(5u, length);
    ASSERT(memcmp(strong, "H2222", 5) == 0);
    char plus[] = "a+b";
    ASSERT_EQ(USFX_ROUTE_SEARCH, usfx_route(&sample.doc, plus, 3, &book,
        &chapter, &verse, &offset, &length, &search_offset));
    ASSERT_EQ(3u, length);
    ASSERT(memcmp(plus, "a+b", 3) == 0);
}

static void test_route_percent_search_integration(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>"
        "the kingdom of heaven<ve/><v id=\"2\"/>kingdom only<ve/></p>"
        "</book></usfx>";
    ASSERT(COMPILE(&sample, document));
    char hash[] = "kingdom%20of";
    uint32_t book = 99, chapter = 99, verse = 99, offset = 99, length = 99;
    uint32_t search_offset = 99;
    ASSERT_EQ(USFX_ROUTE_SEARCH, usfx_route(&sample.doc, hash,
        (uint32_t)strlen(hash), &book, &chapter, &verse, &offset, &length, &search_offset));
    ASSERT_EQ(10u, length);
    usfx_search_hit hits[4];
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT_EQ(USFX_OK, usfx_search(&sample.doc, hash + offset, length, hits, 4,
        &count, &truncated, NULL));
    ASSERT(count >= 1u);
}

static void test_route_references(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>one<ve/></p>"
        "</book><book id=\"ROM\"><c id=\"14\"/><p><v id=\"24\"/>rom<ve/></p>"
        "</book><book id=\"FRT\"><p>front</p></book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t book = 99, chapter = 99, verse = 99, offset = 99, length = 99;
    ASSERT_EQ(USFX_ROUTE_VIEW, route_text(&book, &chapter, &verse, &offset,
        &length, "ROM.14.24"));
    ASSERT_EQ(1u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(24u, verse);
    ASSERT_EQ(0u, offset);
    ASSERT_EQ(0u, length);
    ASSERT_EQ(USFX_ROUTE_VIEW, route_text(&book, &chapter, &verse, &offset,
        &length, "ROM.14"));
    ASSERT_EQ(1u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(0u, verse);
    ASSERT_EQ(USFX_ROUTE_VIEW, route_text(&book, &chapter, &verse, &offset,
        &length, "ROM.14.99"));
    ASSERT_EQ(0u, verse);
    ASSERT_EQ(USFX_ROUTE_SEARCH, route_text(&book, &chapter, &verse, &offset,
        &length, "ROM.14x24"));
    ASSERT_EQ(0u, offset);
    ASSERT_EQ(9u, length);
    ASSERT_EQ(USFX_ROUTE_SEARCH, route_text(&book, &chapter, &verse, &offset,
        &length, "ROM"));
    ASSERT_EQ(3u, length);
    ASSERT_EQ(USFX_ROUTE_VIEW, route_text(&book, &chapter, &verse, &offset,
        &length, "FRT.0"));
    ASSERT_EQ(2u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(0u, verse);
}

// Each case is driven through the mutable-hash contract: the returned query
// span must alias the decoded buffer and stop exactly before the offset suffix.
static void assert_route_offset(const char *text, uint32_t expected_offset,
    const char *expected_query)
{
    assert(text != NULL);
    assert(expected_query != NULL);
    char buffer[256];
    uint32_t hash_length = (uint32_t)strlen(text);
    uint32_t expected_length = (uint32_t)strlen(expected_query);
    assert(hash_length < sizeof(buffer));
    memcpy(buffer, text, hash_length + 1);
    uint32_t book = 99, chapter = 99, verse = 99, offset = 99;
    uint32_t length = 99, search_offset = 99;
    ASSERT_EQ(USFX_ROUTE_SEARCH, usfx_route(&sample.doc, buffer, hash_length,
        &book, &chapter, &verse, &offset, &length, &search_offset));
    ASSERT_EQ(expected_length, length);
    ASSERT_EQ(expected_offset, search_offset);
    ASSERT(memcmp(buffer, expected_query, expected_length) == 0);
}

static void test_route_offset_suffix(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>one<ve/></p>"
        "</book></usfx>";
    ASSERT(COMPILE(&sample, document));
    assert_route_offset("H2222@20", 20, "H2222");
    assert_route_offset("h2222@0", 0, "h2222");
    assert_route_offset("kingdom%20of@40", 40, "kingdom of");
    assert_route_offset("kingdom of@20", 20, "kingdom of");
    assert_route_offset("@20", 20, "");
    // Malformed suffixes fail open: the '@' stays part of the literal query.
    assert_route_offset("H2222@", 0, "H2222@");
    assert_route_offset("H2222@x", 0, "H2222@x");
    assert_route_offset("H2222@4294967296", 0, "H2222@4294967296");
}

static void test_route_offset_leaves_view_untouched(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>one<ve/></p>"
        "</book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t book = 99, chapter = 99, verse = 99, offset = 99;
    uint32_t length = 99, search_offset = 99;

    ASSERT_EQ(USFX_ROUTE_VIEW, route_text(&book, &chapter, &verse, &offset,
        &length, "b=0&c=1@20"));
    ASSERT_EQ(0u, last_route_search_offset);
    ASSERT_EQ(0u, length);
    ASSERT_EQ(USFX_ROUTE_VIEW, route_text(&book, &chapter, &verse, &offset,
        &length, "GEN.1.1"));
    ASSERT_EQ(0u, last_route_search_offset);
    ASSERT_EQ(0u, length);
    ASSERT_EQ(USFX_ROUTE_DEFAULT, usfx_route(&sample.doc, NULL, 0, &book,
        &chapter, &verse, &offset, &length, &search_offset));
    ASSERT_EQ(0u, search_offset);
}

typedef void (*test_function)(void);

static const test_function tests[] = {
    test_route_default,
    test_route_view_and_clamps,
    test_route_search_shapes,
    test_route_percent_decoding,
    test_route_percent_search_integration,
    test_route_references,
    test_route_offset_suffix,
    test_route_offset_leaves_view_untouched,
};

static void run_all_tests(void)
{
    test_count = (uint32_t)(sizeof(tests) / sizeof(tests[0]));
    for (uint32_t index = 0; index < test_count; index += 1) {
        tests[index]();
    }
}
