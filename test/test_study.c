// test_study.c — M5 fragment renderers and neighbour navigation.
//
// The page trusts these fragments blindly (it inserts them with innerHTML), so
// the tests check the exact semantic hooks: encounter order, selection classes,
// data-* attributes, escaped excerpts, and document-edge navigation.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include "lexicon.h"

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

#define FIXTURE_RECORDS_MAX 2048
#define FIXTURE_POOL_MAX 32768
#define FIXTURE_BOOKS_MAX 8
#define FIXTURE_CHAPTERS_MAX 16
#define FIXTURE_VERSES_MAX 64
#define FIXTURE_HITS_MAX 64

typedef struct fixture {
    usfx_record records[FIXTURE_RECORDS_MAX];
    char pool[FIXTURE_POOL_MAX];
    usfx_book_entry books[FIXTURE_BOOKS_MAX];
    usfx_chapter_entry chapters[FIXTURE_CHAPTERS_MAX];
    usfx_verse_entry verses[FIXTURE_VERSES_MAX];
    usfx_compile_buffers buffers;
    usfx_doc doc;
    usfx_search_hit hits[FIXTURE_HITS_MAX];
    char output[16384];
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

static bool run_search(fixture *value, const char *query, uint32_t capacity,
    uint32_t *count_out, uint32_t *truncated_out)
{
    assert(value != NULL);
    assert(count_out != NULL);
    assert(truncated_out != NULL);
    return usfx_search(&value->doc, query, (uint32_t)strlen(query), value->hits,
               capacity, count_out, truncated_out, NULL)
        == USFX_OK;
}

static bool contains(const char *haystack, const char *needle)
{
    assert(haystack != NULL);
    assert(needle != NULL);
    return strstr(haystack, needle) != NULL;
}

static void test_book_list_encounter_and_selection(void)
{
    static const char document[] =
        "<usfx>"
        "<book id=\"FRT\"></book>"
        "<book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>genesis<ve/></p></book>"
        "<book id=\"1CO\"><c id=\"1\"/><p><v id=\"1\"/>one<ve/></p>"
        "<c id=\"2\"/><p><v id=\"1\"/>two<ve/></p></book>"
        "<book id=\"XYZ\"><c id=\"1\"/><p><v id=\"1\"/>other<ve/></p></book>"
        "</usfx>";
    ASSERT(COMPILE(&sample, document));
    ASSERT_EQ(4u, sample.doc.book_count);

    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_book_list(&sample.doc, 1, USFX_INDEX_NONE, sample.output,
        sizeof(sample.output), &length, NULL));
    ASSERT(length > 0);
    ASSERT_EQ('\0', sample.output[length]);
    ASSERT(contains(sample.output,
        "<nav class=\"book-list\" aria-label=\"Books\"><ul>"));
    ASSERT(contains(sample.output, "href=\"#FRT.0\""));
    ASSERT(contains(sample.output, "href=\"#GEN.1\""));
    ASSERT(contains(sample.output, "href=\"#1CO.1\""));
    ASSERT(contains(sample.output, "href=\"#XYZ.1\""));
    ASSERT(contains(sample.output, "href=\"#FRT.0\" data-chapter-count=\"1\""));
    ASSERT(contains(sample.output, "<span class=\"book-name\">Front Matter</span> "
        "<span class=\"book-code\">FRT</span>"));
    ASSERT(!contains(sample.output, "disabled"));
    ASSERT(contains(sample.output,
        "href=\"#GEN.1\" aria-current=\"page\" data-chapter-count=\"1\""));
    // A multi-chapter book is an accordion: its count lives in the summary.
    ASSERT(contains(sample.output, "<span class=\"chapter-count\">2</span></summary>"));
    ASSERT(contains(sample.output, "<span class=\"book-name\">Genesis</span> "
        "<span class=\"book-code\">GEN</span>"));
    ASSERT(contains(sample.output, "<span class=\"book-name\">1 Corinthians</span> "
        "<span class=\"book-code\">1CO</span>"));
    ASSERT(contains(sample.output, "<span class=\"book-name\">XYZ</span>"));
    ASSERT(!contains(sample.output, ">Other<"));
    ASSERT(contains(sample.output, "class=\"book selected\""));
    ASSERT(contains(sample.output, "aria-current=\"page\""));
    const char *frst = strstr(sample.output, "href=\"#FRT.0\"");
    const char *gen = strstr(sample.output, "href=\"#GEN.1\"");
    const char *co = strstr(sample.output, "href=\"#1CO.1\"");
    const char *other = strstr(sample.output, "href=\"#XYZ.1\"");
    ASSERT(frst != NULL && gen != NULL && co != NULL && other != NULL);
    ASSERT(frst < gen && gen < co && co < other);

    ASSERT_EQ(USFX_OK, usfx_render_book_list(&sample.doc, USFX_INDEX_NONE,
        USFX_INDEX_NONE, sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(!contains(sample.output, "book selected"));
    ASSERT(!contains(sample.output, "aria-current"));
    ASSERT_EQ(USFX_OK, usfx_render_book_list(&sample.doc, 99, USFX_INDEX_NONE,
        sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(!contains(sample.output, "book selected"));
}

static void test_book_list_uses_first_chapter_number(void)
{
    static const char document[] =
        "<usfx><book id=\"PSA\"><c id=\"150\"/><p><v id=\"1\"/>psalm<ve/>"
        "</p></book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_book_list(&sample.doc, 0, USFX_INDEX_NONE,
        sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(contains(sample.output,
        "href=\"#PSA.150\" aria-current=\"page\" data-chapter-count=\"1\""));
    ASSERT(!contains(sample.output, "data-book-index"));
}

static uint32_t count_of(const char *haystack, const char *needle);

static void test_book_list_accordion(void)
{
    static const char document[] =
        "<usfx><book id=\"FRT\"></book>"
        "<book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>one<ve/></p>"
        "<c id=\"2\"/><p><v id=\"1\"/>two<ve/></p></book>"
        "<book id=\"JUD\"><c id=\"1\"/><p><v id=\"1\"/>three<ve/></p></book>"
        "</usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_book_list(&sample.doc, 1, 1, sample.output,
        sizeof(sample.output), &length, NULL));
    ASSERT(contains(sample.output, "<details class=\"book\" open>"));
    ASSERT(contains(sample.output, "<summary class=\"selected\" aria-current=\"page\">"));
    ASSERT(contains(sample.output, "<ul class=\"chapters\">"));
    ASSERT(contains(sample.output, "href=\"#GEN.1\">1</a>"));
    ASSERT(contains(sample.output, "href=\"#GEN.2\" class=\"current\">2</a>"));
    // Single-chapter books stay plain anchors; only the accordion has a summary.
    ASSERT(contains(sample.output, "<a class=\"book\" href=\"#FRT.0\""));
    ASSERT(contains(sample.output, "<a class=\"book\" href=\"#JUD.1\""));
    ASSERT_EQ(1u, count_of(sample.output, "<summary"));

    ASSERT_EQ(USFX_OK, usfx_render_book_list(&sample.doc, 1, USFX_INDEX_NONE,
        sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(!contains(sample.output, "class=\"current\""));
    ASSERT(contains(sample.output, "<details class=\"book\" open>"));
    ASSERT_EQ(USFX_OK, usfx_render_book_list(&sample.doc, 1, 99, sample.output,
        sizeof(sample.output), &length, NULL));
    ASSERT(!contains(sample.output, "class=\"current\""));
}

// The selected chapter belongs to the selected book only: every unselected
// accordion must render its whole chapter list without a current marker.
static void test_book_list_non_selected_accordion_has_no_current(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>one<ve/></p>"
        "<c id=\"2\"/><p><v id=\"1\"/>two<ve/></p></book>"
        "<book id=\"EXO\"><c id=\"1\"/><p><v id=\"1\"/>three<ve/></p>"
        "<c id=\"2\"/><p><v id=\"1\"/>four<ve/></p></book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_book_list(&sample.doc, 0, 1, sample.output,
        sizeof(sample.output), &length, NULL));
    ASSERT_EQ(1u, count_of(sample.output, "class=\"current\""));
    ASSERT(contains(sample.output, "href=\"#GEN.2\" class=\"current\">2</a>"));
    ASSERT(!contains(sample.output, "href=\"#EXO.2\" class=\"current\">2</a>"));
    ASSERT(!contains(sample.output, "href=\"#EXO.1\" class=\"current\">1</a>"));
}

static void test_book_list_overflow(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>one<ve/></p>"
        "</book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t length = 0;
    usfx_diag diag = {0};
    ASSERT_EQ(USFX_ERR_HTML_OVERFLOW,
        usfx_render_book_list(&sample.doc, USFX_INDEX_NONE, USFX_INDEX_NONE,
            sample.output, 8, &length, &diag));
}

static void test_book_index_of_code(void)
{
    static const char document[] =
        "<usfx>"
        "<book id=\"FRT\"></book>"
        "<book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>genesis<ve/></p></book>"
        "<book id=\"XYZ\"><c id=\"1\"/><p><v id=\"1\"/>other<ve/></p></book>"
        "</usfx>";
    ASSERT(COMPILE(&sample, document));
    ASSERT_EQ(0u, usfx_doc_book_index_of_code(&sample.doc, "FRT", 3));
    ASSERT_EQ(1u, usfx_doc_book_index_of_code(&sample.doc, "GEN", 3));
    ASSERT_EQ(2u, usfx_doc_book_index_of_code(&sample.doc, "XYZ", 3));
    ASSERT_EQ(USFX_INDEX_NONE, usfx_doc_book_index_of_code(&sample.doc, "MAT", 3));
    ASSERT_EQ(USFX_INDEX_NONE, usfx_doc_book_index_of_code(&sample.doc, "gen", 3));
    ASSERT_EQ(USFX_INDEX_NONE, usfx_doc_book_index_of_code(&sample.doc, NULL, 0));
}

static void test_find_reference(void)
{
    static const char document[] =
        "<usfx>"
        "<book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>one<ve/>"
        "<v id=\"2\"/>two<ve/></p><c id=\"2\"/><p><v id=\"1\"/>three<ve/></p></book>"
        "<book id=\"XYZ\"><c id=\"1\"/><p><v id=\"1\"/>other<ve/></p></book>"
        "<book id=\"FRT\"><p>front</p></book>"
        "<book id=\"JHN\"><c id=\"1\"/><p><v id=\"1\"/>john<ve/></p></book>"
        "</usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t book = 99;
    uint32_t chapter = 99;
    uint32_t verse = 99;

    ASSERT_EQ(1u, usfx_doc_find_reference(&sample.doc, "GEN.1.2", 7,
        &book, &chapter, &verse));
    ASSERT_EQ(0u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(2u, verse);
    ASSERT_EQ(1u, usfx_doc_find_reference(&sample.doc, "GEN.2", 5,
        &book, &chapter, &verse));
    ASSERT_EQ(0u, book);
    ASSERT_EQ(1u, chapter);
    ASSERT_EQ(0u, verse);
    ASSERT_EQ(1u, usfx_doc_find_reference(&sample.doc, "GEN.1.99", 8,
        &book, &chapter, &verse));
    ASSERT_EQ(0u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(0u, verse);
    ASSERT_EQ(1u, usfx_doc_find_reference(&sample.doc, "XYZ.1.1", 7,
        &book, &chapter, &verse));
    ASSERT_EQ(1u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(1u, verse);
    ASSERT_EQ(1u, usfx_doc_find_reference(&sample.doc, "FRT.0", 5,
        &book, &chapter, &verse));
    ASSERT_EQ(2u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(0u, verse);
    ASSERT_EQ(1u, usfx_doc_find_reference(&sample.doc, "FRT.0.1", 7,
        &book, &chapter, &verse));
    ASSERT_EQ(2u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(0u, verse);

    static const char *const misses[] = {
        "ROM", "ROM.x", "ROM.14", "ROM.14.x", "ROM.14.24.5", "rom.14",
        "ZZZ.1.1", "GEN.",
        "GEN.99", "JHN.0", "JHN.0.1", " GEN.1", "GEN.1 ",
        "GEN.4294967296",
    };
    for (uint32_t index = 0;
        index < (uint32_t)(sizeof(misses) / sizeof(misses[0])); index += 1) {
        book = 99; chapter = 99; verse = 99;
        ASSERT_EQ(0u, usfx_doc_find_reference(&sample.doc, misses[index],
            (uint32_t)strlen(misses[index]), &book, &chapter, &verse));
        ASSERT_EQ(USFX_INDEX_NONE, book);
        ASSERT_EQ(USFX_INDEX_NONE, chapter);
        ASSERT_EQ(0u, verse);
    }
}

static void test_search_hits_markup(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>"
        "alpha kingdom omega<ve/></p></book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT(run_search(&sample, "kingdom", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, count,
        truncated, NULL, NULL, 0, 0, sample.output, sizeof(sample.output),
        &length, NULL));
    ASSERT(contains(sample.output, "<div class=\"search-results\">"));
    ASSERT(contains(sample.output,
        "<li><a class=\"search-hit\" href=\"#GEN.1.1\">"));
    ASSERT(contains(sample.output,
        "<span class=\"search-reference\">GEN 1:1</span>"));
    ASSERT(contains(sample.output,
        "<span class=\"search-excerpt\">alpha <mark>kingdom</mark> omega</span>"));
    ASSERT(!contains(sample.output, "search-empty"));
    ASSERT(!contains(sample.output, "data-book-index"));
    ASSERT(!contains(sample.output, "data-chapter-index"));
    ASSERT(!contains(sample.output, "data-verse"));

    // Verse-less hits still render a valid reference anchor; the renderer must
    // omit the third component rather than printing a bogus ".0".
    sample.hits[0].verse_number = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, count,
        truncated, NULL, NULL, 0, 0, sample.output, sizeof(sample.output),
        &length, NULL));
    ASSERT(contains(sample.output, "<a class=\"search-hit\" href=\"#GEN.1\">"));
}

static void test_search_hits_ellipsis_truncated_empty(void)
{
    char document[2048];
    uint32_t offset = (uint32_t)snprintf(document, sizeof(document),
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>");
    for (uint32_t index = 0; index < 40; index += 1) {
        document[offset] = 'a';
        offset += 1;
    }
    offset += (uint32_t)snprintf(document + offset, sizeof(document) - offset,
        " kingdom ");
    for (uint32_t index = 0; index < 200; index += 1) {
        document[offset] = 'b';
        offset += 1;
    }
    offset += (uint32_t)snprintf(document + offset, sizeof(document) - offset,
        "<ve/></p><p><v id=\"2\"/>kingdom<ve/></p></book></usfx>");
    ASSERT(offset < sizeof(document));
    ASSERT(fixture_compile(&sample, document, offset));

    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT(run_search(&sample, "kingdom", 16, &count, &truncated));
    ASSERT_EQ(2u, count);
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, count,
        truncated, NULL, NULL, 0, 0, sample.output, sizeof(sample.output),
        &length, NULL));
    const char *ellipsis = strstr(sample.output, "\xE2\x80\xA6");
    ASSERT(ellipsis != NULL);
    ASSERT(strstr(ellipsis + 3, "\xE2\x80\xA6") != NULL);
    ASSERT(contains(sample.output, "<mark>kingdom</mark>"));

    ASSERT(run_search(&sample, "kingdom", 1, &count, &truncated));
    ASSERT_EQ(1u, count);
    ASSERT_EQ(1u, truncated);
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, count,
        truncated, NULL, NULL, 0, 0, sample.output, sizeof(sample.output),
        &length, NULL));
    ASSERT(contains(sample.output, "<p class=\"search-truncated\">"
        "Showing the first 1 matches.</p>"));

    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, NULL, 0, 0, NULL,
        NULL, 0, 0, sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(contains(sample.output, "<p class=\"search-empty\">No matches.</p>"));
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, NULL, 0, 1, NULL,
        NULL, 0, 0, sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(contains(sample.output, "<p class=\"search-too-many\">"));
}

static void test_search_hits_escape(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>"
        "a &lt; b &amp; c<ve/></p></book></usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT(run_search(&sample, "<", 16, &count, &truncated));
    ASSERT_EQ(1u, count);
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, count,
        truncated, NULL, NULL, 0, 0, sample.output, sizeof(sample.output),
        &length, NULL));
    ASSERT(contains(sample.output, "<mark>&lt;</mark>"));
    ASSERT(contains(sample.output, "search-excerpt\">a "));
    ASSERT(contains(sample.output, " b &amp; c</span>"));
    ASSERT(!contains(sample.output, "< b"));
}

static void test_chapter_nav_fragment(void)
{
    static const char document[] =
        "<usfx>\n"
        "<book id=\"FRT\"></book>\n"
        "<book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>one<ve/></p>"
        "<c id=\"2\"/><p><v id=\"1\"/>two<ve/></p></book>\n"
        "<book id=\"PSA\"><c id=\"150\"/><p><v id=\"1\"/>psalm<ve/></p></book>\n"
        "<book id=\"REV\"><c id=\"22\"/><p><v id=\"1\"/>rev<ve/></p></book>\n"
        "</usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t length = 0;

    ASSERT_EQ(USFX_OK, usfx_render_chapter_nav(&sample.doc, 1, 0,
        sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(contains(sample.output,
        "<a class=\"chapter-nav-prev\" href=\"#FRT.0\">\xE2\x86\x90 FRT 0</a>"));
    ASSERT(contains(sample.output,
        "<a class=\"chapter-nav-next\" href=\"#GEN.2\">GEN 2 \xE2\x86\x92</a>"));
    ASSERT(!contains(sample.output, "data-nav"));

    ASSERT_EQ(USFX_OK, usfx_render_chapter_nav(&sample.doc, 0, 0,
        sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(contains(sample.output,
        "<span class=\"chapter-nav-prev disabled\" aria-disabled=\"true\">"
        "\xE2\x86\x90 Previous</span>"));
    ASSERT(contains(sample.output,
        "<a class=\"chapter-nav-next\" href=\"#GEN.1\">GEN 1 \xE2\x86\x92</a>"));

    ASSERT_EQ(USFX_OK, usfx_render_chapter_nav(&sample.doc, 3, 0,
        sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(contains(sample.output,
        "<a class=\"chapter-nav-prev\" href=\"#PSA.150\">\xE2\x86\x90 PSA 150</a>"));
    ASSERT(contains(sample.output,
        "<span class=\"chapter-nav-next disabled\" aria-disabled=\"true\">"
        "Next \xE2\x86\x92</span>"));

    ASSERT_EQ(USFX_OK, usfx_render_chapter_nav(&sample.doc, 2, 0,
        sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(contains(sample.output, "href=\"#GEN.2\""));
    ASSERT(contains(sample.output, "href=\"#REV.22\""));
}

static void test_nav_neighbor(void)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>one<ve/></p>"
        "<c id=\"2\"/><p><v id=\"1\"/>two<ve/></p></book>"
        "<book id=\"EXO\"><c id=\"1\"/><p><v id=\"1\"/>three<ve/></p></book>"
        "</usfx>";
    ASSERT(COMPILE(&sample, document));
    uint32_t book = 99;
    uint32_t chapter = 99;
    uint32_t found = 99;
    ASSERT_EQ(USFX_OK, usfx_nav_neighbor(&sample.doc, 0, 0, 1, &book, &chapter,
        &found));
    ASSERT_EQ(1u, found);
    ASSERT_EQ(0u, book);
    ASSERT_EQ(1u, chapter);
    ASSERT_EQ(USFX_OK, usfx_nav_neighbor(&sample.doc, 0, 1, 1, &book, &chapter,
        &found));
    ASSERT_EQ(1u, found);
    ASSERT_EQ(1u, book);
    ASSERT_EQ(0u, chapter);
    ASSERT_EQ(USFX_OK, usfx_nav_neighbor(&sample.doc, 1, 0, -1, &book, &chapter,
        &found));
    ASSERT_EQ(1u, found);
    ASSERT_EQ(0u, book);
    ASSERT_EQ(1u, chapter);
    ASSERT_EQ(USFX_OK, usfx_nav_neighbor(&sample.doc, 0, 0, -1, &book, &chapter,
        &found));
    ASSERT_EQ(0u, found);
    ASSERT_EQ(USFX_INDEX_NONE, book);
    ASSERT_EQ(USFX_INDEX_NONE, chapter);
    ASSERT_EQ(USFX_OK, usfx_nav_neighbor(&sample.doc, 1, 0, 1, &book, &chapter,
        &found));
    ASSERT_EQ(0u, found);
    ASSERT_EQ(USFX_INDEX_NONE, book);
    ASSERT_EQ(USFX_INDEX_NONE, chapter);
}

// ---------------------------------------------------------------------------
// Pagination and lexicon-card coverage. The card is exercised against a tiny
// hand-built view: the composer only needs the public view fields and the
// direct-index lookup, so a real blob is reserved for the integration test.
// ---------------------------------------------------------------------------

static usfx_lexicon_header card_header;
static usfx_lexicon_span card_primary[2];
static usfx_lexicon_span card_scholarly[2];
static char card_pool[64];
static usfx_lexicon_view card_view;

static void card_view_init(void)
{
    card_header = (usfx_lexicon_header){0};
    card_header.version = USFX_LEXICON_VERSION;
    card_header.table_count = USFX_LEXICON_TABLE_COUNT;
    card_header.primary_hebrew_base = 1;
    card_header.primary_hebrew_count = 2;
    card_header.primary_greek_base = 1;
    card_header.primary_greek_count = 2;
    card_header.scholarly_hebrew_base = 1;
    card_header.scholarly_hebrew_count = 2;
    card_header.scholarly_greek_base = 1;
    card_header.scholarly_greek_count = 2;
    memset(card_primary, 0, sizeof(card_primary));
    memset(card_scholarly, 0, sizeof(card_scholarly));
    memset(card_pool, 0, sizeof(card_pool));
    memcpy(card_pool, "alphabeta", 9);
    card_primary[0] = (usfx_lexicon_span){0, 5};
    card_scholarly[0] = (usfx_lexicon_span){5, 4};
    card_view = (usfx_lexicon_view){0};
    card_view.header = &card_header;
    card_view.primary_hebrew = card_primary;
    card_view.primary_greek = card_primary;
    card_view.scholarly_hebrew = card_scholarly;
    card_view.scholarly_greek = card_scholarly;
    card_view.string_pool = (const uint8_t *)(const void *)card_pool;
    card_view.string_pool_length_bytes = sizeof(card_pool);
}

// A single compiled chapter plus repeated valid hits is enough to exercise the
// composer's window arithmetic; search itself is covered by test_search.c.
static void fill_hits(uint32_t count)
{
    static const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>a<ve/></p>"
        "</book></usfx>";
    ASSERT(COMPILE(&sample, document));
    ASSERT(count <= FIXTURE_HITS_MAX);
    for (uint32_t index = 0; index < count; index += 1) {
        sample.hits[index] = (usfx_search_hit){0};
        sample.hits[index].book_index = 0;
        sample.hits[index].chapter_index = 0;
        sample.hits[index].verse_number = index + 1;
        sample.hits[index].excerpt_length_bytes = 1;
        sample.hits[index].excerpt[0] = 'a';
    }
}

// Pool spans are not NUL-terminated, so a real-blob assertion must stay inside
// the span instead of letting strstr wander into neighbouring definitions.
static uint32_t count_in_span(const char *bytes, uint32_t length_bytes,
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

static uint32_t count_of(const char *haystack, const char *needle)
{
    assert(haystack != NULL);
    assert(needle != NULL);
    uint32_t count = 0;
    const char *cursor = haystack;
    while ((cursor = strstr(cursor, needle)) != NULL) {
        count += 1;
        cursor += strlen(needle);
    }
    return count;
}

// Drive the linkifier through the public card renderer: a fake view supplies
// definition text, so no internal render state leaks into the suite.
static char anchor_pool[512];
static void render_card_text(const char *text, const char *query)
{
    assert(text != NULL);
    assert(query != NULL);
    card_view_init();
    uint32_t length_bytes = (uint32_t)strlen(text);
    assert(length_bytes < sizeof(anchor_pool));
    memcpy(anchor_pool, text, length_bytes + 1);
    card_primary[0] = (usfx_lexicon_span){0, length_bytes};
    card_view.string_pool = (const uint8_t *)(const void *)anchor_pool;
    card_view.string_pool_length_bytes = length_bytes;
    fill_hits(1);
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 1, 0,
        &card_view, query, (uint32_t)strlen(query), 0, sample.output,
        sizeof(sample.output), &length, NULL));
}

static void test_lexicon_ref_anchor_matrix(void)
{
    render_card_text("1087 baleh from 1086; of 939 see 01086 for 3 times", "H1");
    ASSERT(contains(sample.output, "href=\"#H1086\">1086</a>"));
    ASSERT(contains(sample.output, "href=\"#H939\">939</a>"));
    ASSERT(contains(sample.output, "href=\"#H01086\">01086</a>"));
    ASSERT(contains(sample.output, "href=\"#H3\">3</a>"));
    ASSERT_EQ(4u, count_of(sample.output, "lexicon-ref"));
    ASSERT(contains(sample.output, "1087 baleh"));

    render_card_text("seeforest 42 before 17 123456 12", "H1");
    ASSERT_EQ(0u, count_of(sample.output, "lexicon-ref"));
    ASSERT(contains(sample.output, "seeforest 42"));
    ASSERT(contains(sample.output, "123456"));
}

static void test_lexicon_ref_greek_and_escaping(void)
{
    render_card_text("gumnasia from 1129 see GREEK for 25", "G1");
    ASSERT(contains(sample.output, "href=\"#G1129\">1129</a>"));
    ASSERT(contains(sample.output, "href=\"#G25\">25</a>"));
    ASSERT(!contains(sample.output, "href=\"#H1129\""));

    render_card_text("a < b & c \"d\" from 1086 > e", "H1");
    // HTML text escaping leaves quotes literal; only &, <, > and controls are
    // entities (attribute escaping is a different helper).
    ASSERT(contains(sample.output, "a &lt; b &amp; c \"d\" "));
    ASSERT(contains(sample.output, "href=\"#H1086\">1086</a> &gt; e"));
    ASSERT(!contains(sample.output, "a < b"));
}

static void test_search_hits_card_empty_primary_layer(void)
{
    card_view_init();
    // A scholarly-only entry still resolves, but must not leave an empty shell.
    card_primary[0] = (usfx_lexicon_span){0, 0};
    fill_hits(1);
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 1, 0,
        &card_view, "H1", 2, 0, sample.output, sizeof(sample.output), &length,
        NULL));
    ASSERT(contains(sample.output, "<div class=\"lexicon-card\">"));
    ASSERT(!contains(sample.output, "lexicon-primary"));
    ASSERT(contains(sample.output, "<div class=\"lexicon-scholarly\">beta</div>"));
}

// A popup needs no compiled document, so it takes the same hand-built view as
// the card tests and asserts only the fragment it owns.
static void render_popup(const char *code, const char *word, const char *lemma,
    const usfx_lexicon_view *view)
{
    assert(code != NULL);
    assert(word != NULL);
    assert(lemma != NULL);
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_lexicon_popup(view, code,
        (uint32_t)strlen(code), word, (uint32_t)strlen(word), lemma,
        (uint32_t)strlen(lemma), sample.output, sizeof(sample.output), &length,
        NULL));
    ASSERT(length > 0);
    ASSERT_EQ('\0', sample.output[length]);
}

static void test_lexicon_popup_full_matrix(void)
{
    card_view_init();
    memcpy(anchor_pool, "from 1086 alpha", 15);
    memcpy(anchor_pool + 15, "see 25 beta", 11);
    card_primary[0] = (usfx_lexicon_span){0, 15};
    card_scholarly[0] = (usfx_lexicon_span){15, 11};
    card_view.string_pool = (const uint8_t *)(const void *)anchor_pool;
    card_view.string_pool_length_bytes = 26;
    // Lowercase input resolves through the card's uppercase-prefix rule, while
    // the visible code and both hrefs keep the caller's exact bytes.
    render_popup("h1", "word", "lemma", &card_view);
    ASSERT(contains(sample.output, "<div class=\"strongs-word\">word</div>"));
    ASSERT(contains(sample.output, "<a class=\"strongs-code\" href=\"#h1\">h1</a>"));
    ASSERT(contains(sample.output, "<div class=\"strongs-lemma\">lemma</div>"));
    ASSERT(contains(sample.output,
        "<div class=\"strongs-primary\">from <a class=\"lexicon-ref\" "
        "href=\"#H1086\">1086</a> alpha</div>"));
    ASSERT(contains(sample.output,
        "<div class=\"strongs-scholarly\">see <a class=\"lexicon-ref\" "
        "href=\"#H25\">25</a> beta</div>"));
    ASSERT(contains(sample.output, "href=\"https://studybible.info/strongs/h1\" "
        "target=\"_blank\" rel=\"noopener\">lexicon \xE2\x86\x97</a>"));
    ASSERT_EQ(2u, count_of(sample.output, "lexicon-ref"));
    const char *primary = strstr(sample.output, "strongs-primary");
    const char *scholarly = strstr(sample.output, "strongs-scholarly");
    const char *external = strstr(sample.output, "strongs-external");
    ASSERT(primary != NULL && scholarly != NULL && external != NULL);
    ASSERT(primary < scholarly && scholarly < external);
}

static void test_lexicon_popup_escaping_and_optional_lines(void)
{
    card_view_init();
    memcpy(anchor_pool, "for 3", 5);
    card_primary[0] = (usfx_lexicon_span){0, 5};
    card_scholarly[0] = (usfx_lexicon_span){0, 0};
    card_view.string_pool = (const uint8_t *)(const void *)anchor_pool;
    card_view.string_pool_length_bytes = 5;
    render_popup("G1", "<word&>", "a\"b", &card_view);
    ASSERT(contains(sample.output,
        "<div class=\"strongs-word\">&lt;word&amp;&gt;</div>"));
    ASSERT(contains(sample.output, "<div class=\"strongs-lemma\">a\"b</div>"));
    ASSERT(contains(sample.output, "href=\"#G3\">3</a>"));
    ASSERT(!contains(sample.output, "href=\"#H3\""));
    ASSERT(!contains(sample.output, "strongs-scholarly"));

    // Empty optional spans and a non-Strong's code still leave a valid popup;
    // attribute escaping keeps a quote in the code inside the href.
    render_popup("H1\"x", "", "", NULL);
    ASSERT(!contains(sample.output, "strongs-word"));
    ASSERT(!contains(sample.output, "strongs-lemma"));
    ASSERT(contains(sample.output, "href=\"#H1&quot;x\">H1\"x</a>"));
    ASSERT(contains(sample.output,
        "href=\"https://studybible.info/strongs/H1&quot;x\""));
    ASSERT(!contains(sample.output, "strongs-primary"));
}

static void test_lexicon_popup_null_lexicon_and_miss(void)
{
    render_popup("H1", "word", "lemma", NULL);
    ASSERT(contains(sample.output, "<div class=\"strongs-word\">word</div>"));
    ASSERT(contains(sample.output,
        "<a class=\"strongs-code\" href=\"#H1\">H1</a>"));
    ASSERT(contains(sample.output, "<div class=\"strongs-lemma\">lemma</div>"));
    ASSERT(!contains(sample.output, "strongs-primary"));
    ASSERT(!contains(sample.output, "strongs-scholarly"));
    ASSERT(contains(sample.output, "strongs-external"));

    card_view_init();
    render_popup("H99", "word", "lemma", &card_view);
    ASSERT(!contains(sample.output, "strongs-primary"));
    ASSERT(!contains(sample.output, "strongs-scholarly"));
    ASSERT(contains(sample.output, "strongs-external"));
    ASSERT(contains(sample.output,
        "<a class=\"strongs-code\" href=\"#H99\">H99</a>"));
}

static void test_lexicon_popup_overflow(void)
{
    card_view_init();
    uint32_t length = 777;
    usfx_diag diag = {0};
    ASSERT_EQ(USFX_ERR_HTML_OVERFLOW,
        usfx_render_lexicon_popup(&card_view, "H1", 2, "word", 4, "lemma", 5,
            sample.output, 8, &length, &diag));
    ASSERT_EQ(777u, length);
    ASSERT_EQ(0u, diag.line);
    ASSERT_EQ((uint32_t)USFX_ELEMENT_NONE, diag.element);
    ASSERT_EQ(USFX_OK,
        usfx_render_lexicon_popup(&card_view, "H1", 2, "word", 4, "lemma", 5,
            sample.output, sizeof(sample.output), &length, &diag));
    ASSERT(length > 0);
    ASSERT_EQ('\0', sample.output[length]);
}

static void test_search_hits_pagination_first_page(void)
{
    card_view_init();
    fill_hits(45);
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 45, 0,
        &card_view, "H1", 2, 0, sample.output, sizeof(sample.output), &length,
        NULL));
    ASSERT_EQ(10u, count_of(sample.output, "class=\"search-hit\""));
    ASSERT(contains(sample.output, "<div class=\"lexicon-card\">"
        "<div class=\"lexicon-code\">H1</div>"));
    ASSERT(contains(sample.output, "<div class=\"lexicon-primary\">alpha</div>"));
    ASSERT(contains(sample.output, "<div class=\"lexicon-scholarly\">beta</div>"));
    ASSERT(contains(sample.output, "<p class=\"hits-range\">Showing 1–10 of 45.</p>"));
    ASSERT(contains(sample.output, "<a class=\"hits-next\" href=\"#H1@10\">"));
    ASSERT(contains(sample.output, "<span class=\"hits-prev disabled\" "
        "aria-disabled=\"true\">"));
    const char *card = strstr(sample.output, "lexicon-card");
    const char *list = strstr(sample.output, "search-hits");
    ASSERT(card != NULL && list != NULL && card < list);
}

static void test_search_hits_pagination_later_and_clamp(void)
{
    fill_hits(45);
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 45, 0,
        NULL, "kingdom", 7, 10, sample.output, sizeof(sample.output), &length,
        NULL));
    ASSERT_EQ(10u, count_of(sample.output, "class=\"search-hit\""));
    ASSERT(contains(sample.output, "<p class=\"hits-range\">Showing 11–20 of 45.</p>"));
    ASSERT(contains(sample.output, "<a class=\"hits-prev\" href=\"#kingdom@0\">"));
    ASSERT(contains(sample.output, "<a class=\"hits-next\" href=\"#kingdom@20\">"));

    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 45, 0,
        NULL, "kingdom", 7, 999, sample.output, sizeof(sample.output), &length,
        NULL));
    ASSERT_EQ(5u, count_of(sample.output, "class=\"search-hit\""));
    ASSERT(contains(sample.output, "<p class=\"hits-range\">Showing 41–45 of 45.</p>"));
    ASSERT(contains(sample.output, "<a class=\"hits-prev\" href=\"#kingdom@30\">"));
    ASSERT(contains(sample.output, "<span class=\"hits-next disabled\" "
        "aria-disabled=\"true\">"));
}

static void test_search_hits_range_truncation_and_escape(void)
{
    fill_hits(45);
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 45, 1,
        NULL, "kingdom", 7, 0, sample.output, sizeof(sample.output), &length,
        NULL));
    ASSERT(contains(sample.output, "<p class=\"hits-range\">Showing 1–10 of 45+.</p>"));
    ASSERT(contains(sample.output, "<p class=\"search-truncated\">"));

    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 45, 0,
        NULL, "a&\"b", 4, 10, sample.output, sizeof(sample.output), &length,
        NULL));
    ASSERT(contains(sample.output, "href=\"#a&amp;&quot;b@0\""));
    ASSERT(contains(sample.output, "href=\"#a&amp;&quot;b@20\""));

    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 45, 0,
        NULL, NULL, 0, 0, sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(!contains(sample.output, "hits-range"));
    ASSERT(!contains(sample.output, "hits-prev"));
    ASSERT(!contains(sample.output, "hits-next"));
}

static void test_search_hits_card_misses(void)
{
    card_view_init();
    fill_hits(45);
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 45, 0,
        &card_view, "kingdom", 7, 0, sample.output, sizeof(sample.output),
        &length, NULL));
    ASSERT(!contains(sample.output, "lexicon-card"));

    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 45, 0,
        NULL, "H1", 2, 0, sample.output, sizeof(sample.output), &length, NULL));
    ASSERT(!contains(sample.output, "lexicon-card"));

    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 45, 0,
        &card_view, "H99", 3, 0, sample.output, sizeof(sample.output), &length,
        NULL));
    ASSERT(!contains(sample.output, "lexicon-card"));
}

// ---------------------------------------------------------------------------
// Real-fixture integration: the card and paging must work over the same
// compiled Bible and lexicon blob the reader ships. Both caches are gitignored,
// so a checkout without them reports a skip instead of failing the suite.
// ---------------------------------------------------------------------------

typedef struct real_study {
    uint8_t *input;
    uint8_t *blob;
    usfx_record *records;
    char *pool;
    usfx_book_entry *books;
    usfx_chapter_entry *chapters;
    usfx_verse_entry *verses;
    usfx_search_hit *hits;
    uint32_t input_length;
    uint32_t blob_length;
    usfx_doc doc;
    usfx_lexicon_view view;
} real_study;

static const char *find_study_file(const char *const *candidates, uint32_t count)
{
    assert(candidates != NULL);
    for (uint32_t index = 0; index < count; index += 1) {
        FILE *file = fopen(candidates[index], "rb");
        if (file != NULL) {
            fclose(file);
            return candidates[index];
        }
    }
    return NULL;
}

static uint8_t *read_study_file(const char *path, uint32_t *length_out)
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
        free(bytes);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *length_out = (uint32_t)length;
    return bytes;
}

static void test_lexicon_ref_real_blob(void)
{
    static const char *const paths[] = {
        "cache/lexicon/lexicon.bin", "../cache/lexicon/lexicon.bin",
        "../../cache/lexicon/lexicon.bin",
    };
    const char *path = find_study_file(paths, 3u);
    if (path == NULL) {
        fprintf(stderr, "SKIP real lexicon blob\n");
        return;
    }
    uint32_t length = 0;
    uint8_t *blob = read_study_file(path, &length);
    if (blob == NULL) {
        fprintf(stderr, "SKIP real lexicon blob read\n");
        return;
    }
    usfx_lexicon_view view;
    ASSERT(usfx_lexicon_blob_validate(blob, length, &view));
    usfx_lexicon_result result;
    ASSERT_EQ(1u, usfx_lexicon_entry(&view, "H1087", 5, &result));
    const char *text = (const char *)(const void *)(view.string_pool
        + result.primary.offset_bytes);
    ASSERT(count_in_span(text, result.primary.length_bytes, "from 1086") == 1);

    card_view = view;
    card_primary[0] = result.primary;
    fill_hits(1);
    uint32_t output_length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&sample.doc, sample.hits, 1, 0,
        &card_view, "H1087", 5, 0, sample.output, sizeof(sample.output),
        &output_length, NULL));
    ASSERT(contains(sample.output, "href=\"#H1086\">1086</a>"));
    free(blob);
}

static void real_study_free(real_study *value)
{
    assert(value != NULL);
    free(value->input);
    free(value->blob);
    free(value->records);
    free(value->pool);
    free(value->books);
    free(value->chapters);
    free(value->verses);
    free(value->hits);
    memset(value, 0, sizeof(*value));
}

static bool real_study_load(real_study *value)
{
    assert(value != NULL);
    memset(value, 0, sizeof(*value));
    static const char *const fixture_paths[] = {
        "cache/web/eng-web_usfx.xml", "../cache/web/eng-web_usfx.xml",
        "../../cache/web/eng-web_usfx.xml",
    };
    static const char *const lexicon_paths[] = {
        "cache/lexicon/lexicon.bin", "../cache/lexicon/lexicon.bin",
        "../../cache/lexicon/lexicon.bin",
    };
    const char *fixture = find_study_file(fixture_paths, 3u);
    const char *lexicon = find_study_file(lexicon_paths, 3u);
    if (fixture == NULL || lexicon == NULL) return false;
    value->input = read_study_file(fixture, &value->input_length);
    value->blob = read_study_file(lexicon, &value->blob_length);
    if (value->input == NULL || value->blob == NULL) return false;
    if (!usfx_lexicon_blob_validate(value->blob, value->blob_length,
            &value->view)) {
        return false;
    }
    value->records = malloc(4u * 1024u * 1024u * sizeof(*value->records));
    value->pool = malloc(40u * 1024u * 1024u);
    value->books = malloc(256u * sizeof(*value->books));
    value->chapters = malloc(4096u * sizeof(*value->chapters));
    value->verses = malloc(65536u * sizeof(*value->verses));
    value->hits = malloc(1024u * sizeof(*value->hits));
    if (value->records == NULL || value->pool == NULL || value->books == NULL
        || value->chapters == NULL || value->verses == NULL
        || value->hits == NULL) {
        return false;
    }
    usfx_compile_buffers buffers = {
        value->records, 4u * 1024u * 1024u, value->pool, 40u * 1024u * 1024u,
        value->books, 256u, value->chapters, 4096u, value->verses, 65536u,
    };
    usfx_diag diag = {0};
    return usfx_compile((const char *)value->input, value->input_length,
        &buffers, &value->doc, &diag) == USFX_OK;
}

static void test_search_hits_real_fixture(void)
{
    real_study real;
    if (!real_study_load(&real)) {
        fprintf(stderr, "SKIP real fixture or lexicon blob\n");
        real_study_free(&real);
        return;
    }
    uint32_t count = 0;
    uint32_t truncated = 0;
    ASSERT_EQ(USFX_OK, usfx_search(&real.doc, "H2222", 5, real.hits, 1024,
        &count, &truncated, NULL));
    ASSERT_EQ(1u, count);
    uint32_t length = 0;
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&real.doc, real.hits, count,
        truncated, &real.view, "H2222", 5, 0, sample.output,
        sizeof(sample.output), &length, NULL));
    ASSERT(contains(sample.output, "<div class=\"lexicon-card\">"));
    ASSERT(contains(sample.output, "<div class=\"lexicon-code\">H2222</div>"));
    ASSERT(contains(sample.output, "PSA 72:6"));
    ASSERT(contains(sample.output, "<mark>water</mark>"));
    ASSERT(contains(sample.output, "Showing 1–1 of 1."));

    ASSERT_EQ(USFX_OK, usfx_search(&real.doc, "kingdom", 7, real.hits, 1024,
        &count, &truncated, NULL));
    ASSERT_EQ(554u, count);
    ASSERT_EQ(0u, truncated);
    ASSERT_EQ(56u, (count + USFX_SEARCH_HITS_PER_PAGE - 1)
        / USFX_SEARCH_HITS_PER_PAGE);
    ASSERT_EQ(USFX_OK, usfx_render_search_hits(&real.doc, real.hits, count,
        truncated, NULL, "kingdom", 7, 550, sample.output,
        sizeof(sample.output), &length, NULL));
    ASSERT(contains(sample.output, "Showing 551–554 of 554."));
    ASSERT_EQ(4u, count_of(sample.output, "class=\"search-hit\""));
    ASSERT(contains(sample.output, "<a class=\"hits-prev\" href=\"#kingdom@540\">"));
    ASSERT(contains(sample.output, "<span class=\"hits-next disabled\" "
        "aria-disabled=\"true\">"));
    real_study_free(&real);
}

typedef void (*test_function)(void);

static const test_function tests[] = {
    test_book_list_encounter_and_selection,
    test_book_list_uses_first_chapter_number,
    test_book_list_accordion,
    test_book_list_non_selected_accordion_has_no_current,
    test_book_list_overflow,
    test_book_index_of_code,
    test_find_reference,
    test_search_hits_markup,
    test_search_hits_ellipsis_truncated_empty,
    test_search_hits_escape,
    test_nav_neighbor,
    test_chapter_nav_fragment,
    test_search_hits_pagination_first_page,
    test_search_hits_pagination_later_and_clamp,
    test_search_hits_range_truncation_and_escape,
    test_search_hits_card_misses,
    test_lexicon_ref_anchor_matrix,
    test_lexicon_ref_greek_and_escaping,
    test_search_hits_card_empty_primary_layer,
    test_lexicon_popup_full_matrix,
    test_lexicon_popup_escaping_and_optional_lines,
    test_lexicon_popup_null_lexicon_and_miss,
    test_lexicon_popup_overflow,
    test_lexicon_ref_real_blob,
    test_search_hits_real_fixture,
};

static void run_all_tests(void)
{
    test_count = (uint32_t)(sizeof(tests) / sizeof(tests[0]));
    for (uint32_t index = 0; index < test_count; index += 1) {
        tests[index]();
    }
}
