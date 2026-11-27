// test_render_html.c — exact HTML fragment tests for the M3 renderer.
//
// The sample document exercises the mapping rules deliberately: sfm/style
// classes, a level suffix, verse and note spans, word data attributes, tables,
// milestones, a figure (without an <img>), suppression, and caller semantics.
// A second group covers overflow, attribute limits, control replacement, and
// class sanitisation.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include <assert.h>
#include <stdbool.h>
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

#define FIXTURE_RECORDS_MAX 256
#define FIXTURE_POOL_MAX 65536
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
    char output[8192];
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

static const char sample_document[] =
    "<usfx><book id=\"GEN\">"
    "<id id=\"GEN\">World English Bible</id><h>Genesis</h>"
    "<toc level=\"1\">Genesis</toc><c id=\"1\"/>"
    "<p sfm=\"mt\" style=\"mt1\">Title</p>"
    "<p><v id=\"1\" bcv=\"GEN.1.1\"/><w s=\"H1\" lemma=\"l\">In</w> the "
    "<nd>LORD</nd><f caller=\"+\"><fr>1:1</fr><ft>note</ft></f></p>"
    "<q style=\"q1\" level=\"1\">line</q>"
    "<table><tr><th level=\"1\">H</th><tc level=\"2\">C</tc></tr></table>"
    "<milestone sfm=\"ms\" level=\"1\"/>"
    "<fig><caption>Cap</caption><catalog>img.png</catalog></fig>"
    "<p><f caller=\"-\"><ft>quiet</ft></f><f caller=\"xyz\"><ft>loud</ft></f></p>"
    "<rem>hidden remark</rem><generated>derived</generated>"
    "<c id=\"2\"/><p style=\"p\">Second</p><cp id=\"3\"/><p style=\"p\">Third</p>"
    "</book></usfx>";

static usfx_status render_chapter(fixture *value, uint32_t book_index,
    uint32_t chapter_index, uint32_t capacity_bytes, uint32_t *length_bytes_out,
    usfx_diag *diag)
{
    assert(value != NULL);
    assert(length_bytes_out != NULL);
    return usfx_render_html(&value->doc, book_index, chapter_index, value->output,
        capacity_bytes, length_bytes_out, diag);
}

static const char sample_html[] =
    "<section class=\"chapter\" id=\"C-GEN-1\" data-book=\"GEN\" data-chapter=\"1\">\n"
    "<div class=\"chapter-label\" id=\"V-GEN-1-0\">1</div>\n"
    "<div class=\"mt\">Title</div>"
    "<div class=\"p\"><span class=\"verse\" id=\"V-GEN-1-1\" "
    "data-bcv=\"GEN.1.1\" data-verse-number=\"1\">1</span>"
    "<span class=\"w\" data-v=\"1\" data-s=\"H1\" data-lemma=\"l\">In</span> the "
    "<span class=\"nd\">LORD</span>"
    "<span class=\"note f\" role=\"doc-footnote\" data-caller=\"+\">"
    "<sup class=\"notemark\">*</sup><span class=\"fr\">1:1</span>"
    "<span class=\"ft\">note</span></span></div>"
    "<div class=\"q1\">line</div>"
    "<table class=\"table\"><tbody><tr><th class=\"th\">H</th>"
    "<td class=\"tc\">C</td></tr></tbody></table>"
    "<span class=\"milestone\" data-sfm=\"ms\" data-level=\"1\"></span>"
    "<figure class=\"fig\"><figcaption class=\"caption\">Cap</figcaption>"
    "<span class=\"catalog\">img.png</span></figure>"
    "<div class=\"p\"><span class=\"note f\" role=\"doc-footnote\" data-caller=\"-\">"
    "<span class=\"ft\">quiet</span></span>"
    "<span class=\"note f\" role=\"doc-footnote\" data-caller=\"xyz\">"
    "<sup class=\"notemark\">xyz</sup><span class=\"ft\">loud</span></span></div>"
    "</section>";

static void test_html_sample_fragment(void)
{
    fixture value;
    usfx_diag diag = {0};
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, sample_document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_chapter(&value, 0, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    ASSERT_EQ((uint32_t)sizeof(sample_html) - 1, length_bytes);
    ASSERT(strcmp(value.output, sample_html) == 0);
    ASSERT(strstr(value.output, "<img") == NULL);
    ASSERT(strstr(value.output, "hidden remark") == NULL);
    ASSERT(strstr(value.output, "derived") == NULL);
    ASSERT_EQ('\0', value.output[length_bytes]);
}

// KJV emits <nd> for the divine name; the golden sample covers it too, but an
// explicit case documents the contract for the third slot's most common style.
static void test_html_nd_element(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"1\"/>"
        "the <nd>LORD</nd> said<ve/></p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)render_chapter(&value, 0, 0,
        (uint32_t)sizeof(value.output), &length_bytes, &diag));
    // The generic character-style mapping yields a span; the page stylesheet
    // already gives .nd its small-caps presentation.
    ASSERT(strstr(value.output, "<span class=\"nd\">LORD</span>") != NULL);
    ASSERT(strstr(value.output, "the <span class=\"nd\">LORD</span> said") != NULL);
}

static void test_html_empty_chapter(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_chapter(&value, 0, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    const char expected[] =
        "<section class=\"chapter\" id=\"C-GEN-1\" data-book=\"GEN\" data-chapter=\"1\">\n"
        "<div class=\"chapter-label\" id=\"V-GEN-1-0\">1</div>\n</section>";
    ASSERT_EQ((uint32_t)sizeof(expected) - 1, length_bytes);
    ASSERT(strcmp(value.output, expected) == 0);
}

static void test_html_synthesized_chapter(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] =
        "<usfx><book id=\"FRT\"><p>preface</p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    ASSERT_EQ(1u, value.doc.chapter_count);
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_chapter(&value, 0, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    const char expected[] =
        "<section class=\"chapter\" id=\"C-FRT-0\" data-book=\"FRT\" data-chapter=\"0\">\n"
        "<div class=\"p\">preface</div></section>";
    ASSERT_EQ((uint32_t)sizeof(expected) - 1, length_bytes);
    ASSERT(strcmp(value.output, expected) == 0);
    ASSERT(strstr(value.output, "chapter-label") == NULL);
}

static void test_html_overflow_retry(void)
{
    fixture value;
    usfx_diag diag = {0};
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, sample_document, &diag));
    uint32_t length_bytes = 12345;
    ASSERT_EQ((uint32_t)USFX_ERR_HTML_OVERFLOW,
        (uint32_t)render_chapter(&value, 0, 0, 10, &length_bytes, &diag));
    ASSERT_EQ(12345u, length_bytes);
    ASSERT_EQ(0u, diag.line);
    ASSERT_EQ(0u, diag.column);
    ASSERT_EQ(0u, diag.byte_offset);
    ASSERT_EQ((uint32_t)USFX_ELEMENT_NONE, diag.element);

    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_chapter(&value, 0, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    ASSERT_EQ((uint32_t)sizeof(sample_html) - 1, length_bytes);
}

static void test_html_control_replacement(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/><p>a&#1;b</p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_chapter(&value, 0, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    const char expected[] = "<div class=\"p\">a\xEF\xBF\xBD" "b</div>";
    ASSERT(strstr(value.output, expected) != NULL);
}

static void test_html_class_sanitisation(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/>"
        "<p sfm=\"a b\">x</p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_chapter(&value, 0, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    ASSERT(strstr(value.output, "<div class=\"a-b\">x</div>") != NULL);
}

static void test_html_rejects_oversized_attribute(void)
{
    fixture value;
    char document[20000];
    uint32_t length_bytes = 0;
    const char opener[] = "<usfx><book id=\"GEN\"><c id=\"1\"/><p><w s=\"";
    memcpy(document, opener, sizeof(opener) - 1);
    length_bytes += (uint32_t)sizeof(opener) - 1;
    for (uint32_t index = 0; index < USFX_TEXT_BYTES_MAX + 1; index += 1) {
        document[length_bytes] = 'H';
        length_bytes += 1;
    }
    const char closer[] = "\">word</w></p></book></usfx>";
    memcpy(document + length_bytes, closer, sizeof(closer) - 1);
    length_bytes += (uint32_t)sizeof(closer) - 1;

    usfx_diag diag = {0};
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)fixture_compile(&value, document, length_bytes, &diag));
    uint32_t html_length_bytes = 777;
    ASSERT_EQ((uint32_t)USFX_ERR_RENDER_ATTRIBUTE,
        (uint32_t)render_chapter(&value, 0, 0, (uint32_t)sizeof(value.output),
            &html_length_bytes, &diag));
    ASSERT_EQ(777u, html_length_bytes);
    ASSERT_EQ((uint32_t)USFX_ELEMENT_W, diag.element);
    ASSERT_EQ(0u, diag.line);
    ASSERT_EQ(0u, diag.column);
}

static void test_html_escapes_text(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/>"
        "<p>&lt;&amp;&gt;</p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_chapter(&value, 0, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    ASSERT(strstr(value.output, "&lt;&amp;&gt;") != NULL);
}

static uint32_t count_occurrences(const char *haystack, const char *needle)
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

// data-v is a verse property, not a class property: a w nested in wj, nd or q
// must still carry the number of the enclosing v.
static void test_html_word_verse_data_in_nested_styles(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"3\"/>"
        "<w s=\"H1\">plain</w> <wj><w s=\"H2\">nested</w></wj>"
        " <nd><w>LORD</w></nd> <q style=\"q2\"><w>line</w></q><ve/></p>"
        "</book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)render_chapter(&value, 0, 0,
        (uint32_t)sizeof(value.output), &length_bytes, &diag));
    ASSERT(strstr(value.output,
        "<span class=\"w\" data-v=\"3\" data-s=\"H1\">plain</span>") != NULL);
    ASSERT(strstr(value.output,
        "<span class=\"w\" data-v=\"3\" data-s=\"H2\">nested</span>") != NULL);
    ASSERT(strstr(value.output,
        "<span class=\"w\" data-v=\"3\">LORD</span>") != NULL);
    ASSERT(strstr(value.output,
        "<span class=\"w\" data-v=\"3\">line</span>") != NULL);
    ASSERT_EQ(4u, count_occurrences(value.output, "data-v=\"3\""));
}

// A Psalm title has no verse id, so its words use 0; once ve closes the verse,
// ordinary words carry no data-v at all.
static void test_html_word_verse_data_psalm_title_and_ve(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] =
        "<usfx><book id=\"PSA\"><c id=\"1\"/>"
        "<p><d sfm=\"d\"><w>Title</w></d></p>"
        "<p><w>outside</w></p>"
        "<p><v id=\"1\"/><w>word</w><ve/><w>after</w></p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)render_chapter(&value, 0, 0,
        (uint32_t)sizeof(value.output), &length_bytes, &diag));
    ASSERT(strstr(value.output,
        "<span class=\"w\" data-v=\"0\">Title</span>") != NULL);
    ASSERT(strstr(value.output, "<span class=\"w\">outside</span>") != NULL);
    ASSERT(strstr(value.output,
        "<span class=\"w\" data-v=\"1\">word</span>") != NULL);
    ASSERT(strstr(value.output, "<span class=\"w\">after</span>") != NULL);
    ASSERT_EQ(2u, count_occurrences(value.output, "data-v="));
}

static void test_html_word_verse_data_suppressed_in_notes(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] =
        "<usfx><book id=\"GEN\"><c id=\"1\"/><p><v id=\"5\"/>"
        "<w s=\"H1\">text</w>"
        "<f caller=\"+\"><ft><w s=\"H2\">note</w></ft></f>"
        "<x caller=\"+\"><xt><w s=\"H3\">xnote</w></xt></x>"
        "<w s=\"H4\">tail</w><ve/></p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)render_chapter(&value, 0, 0,
        (uint32_t)sizeof(value.output), &length_bytes, &diag));
    ASSERT(strstr(value.output,
        "<span class=\"w\" data-v=\"5\" data-s=\"H1\">text</span>") != NULL);
    ASSERT(strstr(value.output,
        "<span class=\"w\" data-v=\"5\" data-s=\"H4\">tail</span>") != NULL);
    ASSERT(strstr(value.output,
        "<span class=\"w\" data-s=\"H2\">note</span>") != NULL);
    ASSERT(strstr(value.output,
        "<span class=\"w\" data-s=\"H3\">xnote</span>") != NULL);
    ASSERT_EQ(2u, count_occurrences(value.output, "data-v="));
}

typedef void (*test_function)(void);

static const test_function tests[] = {
    test_html_sample_fragment,
    test_html_nd_element,
    test_html_empty_chapter,
    test_html_synthesized_chapter,
    test_html_overflow_retry,
    test_html_control_replacement,
    test_html_class_sanitisation,
    test_html_rejects_oversized_attribute,
    test_html_escapes_text,
    test_html_word_verse_data_in_nested_styles,
    test_html_word_verse_data_psalm_title_and_ve,
    test_html_word_verse_data_suppressed_in_notes,
};

static void run_all_tests(void)
{
    test_count = (uint32_t)(sizeof(tests) / sizeof(tests[0]));
    for (uint32_t index = 0; index < test_count; index += 1) {
        tests[index]();
    }
}
