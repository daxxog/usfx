// test_render_usfm.c — exact USFM tests and the eBible differential golden.
//
// The unit sample pins every form the contract calls out: paragraph and
// character markers, note fields, word attributes, cp/toc, milestones, figures,
// and the documented losses. The golden compiles the real WEB USFX, renders
// every book, and compares against eBible's own USFM after a deliberately small
// and documented normalization set:
//
//   1. Any run of ASCII whitespace becomes one space. USFX keeps the source's
//      line wrapping; eBible's USFM replaces it with spaces and leaves trailing
//      spaces after markers.
//   2. "\+name" becomes "\name". USFX stores flattened nested-marker text
//      (for example \wh) where the USFM source used the \+wh form.
//   3. Whitespace immediately before a note-field marker is removed. USFX text
//      keeps a trailing space inside fields like fqa; eBible trims it.
//
// These are source/formatting differences, not semantic losses. Everything else
// must match byte-for-byte after normalization.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static const char sample_usfm[] =
    "\\id GEN World English Bible\n"
    "\\h Genesis\n"
    "\\toc1 Genesis\n"
    "\\c 1\n"
    "\\mt1 Title\n"
    "\\p \n"
    "\\v 1 \\w In|strong=\"H1\"|lemma=\"l\"\\w* the \\nd LORD\\nd*"
    "\\f + \\fr 1:1 \\ft note\\f*\n"
    "\\q1 line\n"
    "\\tr \\th1 H \\tc2 C\n"
    "\\ms \\fig |cap=\"Cap\"|src=\"img.png\"\\fig*\n"
    "\\p \\f \\ft quiet\\f*\\f xyz \\ft loud\\f*\n"
    "\\rem hidden remark\n"
    "\\c 2\n"
    "\\p Second\n"
    "\\cp 3\n"
    "\\p Third\n";

static usfx_status render_book(fixture *value, uint32_t book_index,
    uint32_t capacity_bytes, uint32_t *length_bytes_out, usfx_diag *diag)
{
    assert(value != NULL);
    assert(length_bytes_out != NULL);
    return usfx_render_usfm(&value->doc, book_index, value->output, capacity_bytes,
        length_bytes_out, diag);
}

static void test_usfm_sample_book(void)
{
    fixture value;
    usfx_diag diag = {0};
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, sample_document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_book(&value, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    ASSERT_EQ((uint32_t)sizeof(sample_usfm) - 1, length_bytes);
    ASSERT(strcmp(value.output, sample_usfm) == 0);
    ASSERT_EQ('\0', value.output[length_bytes]);
}

static void test_usfm_overflow_retry(void)
{
    fixture value;
    usfx_diag diag = {0};
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, sample_document, &diag));
    uint32_t length_bytes = 54321;
    ASSERT_EQ((uint32_t)USFX_ERR_USFM_OVERFLOW,
        (uint32_t)render_book(&value, 0, 8, &length_bytes, &diag));
    ASSERT_EQ(54321u, length_bytes);
    ASSERT_EQ(0u, diag.line);
    ASSERT_EQ(0u, diag.column);
    ASSERT(diag.byte_offset > 0);
    ASSERT(diag.element != (uint32_t)USFX_ELEMENT_NONE);

    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_book(&value, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    ASSERT_EQ((uint32_t)sizeof(sample_usfm) - 1, length_bytes);
}

static void test_usfm_control_replacement(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/>"
        "<p>a&#1;b</p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_book(&value, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    ASSERT(strstr(value.output, "a\xEF\xBF\xBD" "b") != NULL);
}

static void test_usfm_rejects_unquotable_attribute(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/>"
        "<p><w s=\"a|b\">x</w></p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 999;
    ASSERT_EQ((uint32_t)USFX_ERR_RENDER_ATTRIBUTE,
        (uint32_t)render_book(&value, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    ASSERT_EQ(999u, length_bytes);
    ASSERT_EQ((uint32_t)USFX_ELEMENT_W, diag.element);
    ASSERT_EQ(0u, diag.line);
}

static void test_usfm_word_attribute_order(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/><p>"
        "<w strong=\"G1\" s=\"H2\" lemma=\"L\" l=\"X\" m=\"M\" x-morph=\"Y\" "
        "gloss=\"G\" plural=\"true\" srcloc=\"SRC\" src=\"S\" who=\"W\" "
        "link-href=\"LH\" link-title=\"LT\" link-id=\"LI\">word</w>"
        "</p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_book(&value, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    const char expected[] =
        "\\w word|strong=\"G1\"|lemma=\"L\"|morph=\"M\"|gloss=\"G\"|plural=\"true\""
        "|srcloc=\"SRC\"|src=\"S\"|who=\"W\"|link-href=\"LH\"|link-title=\"LT\""
        "|link-id=\"LI\"\\w*";
    ASSERT(strstr(value.output, expected) != NULL);
}

static void test_usfm_loss_list_and_note_caller(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/><p>"
        "<ref tgt=\"GEN.1.1\">reftext</ref>"
        "<generated>gen</generated><sectionBoundary/><optionalLineBreak/>"
        "<milestone sfm=\"ms\" level=\"2\" attribute=\"x\"/>"
        "<sidebar>side</sidebar><jmp>jump</jmp>"
        "<va>alt</va><vp>pub</vp><ca>altc</ca>"
        "<f caller=\"\"><ft>auto</ft></f>"
        "</p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_book(&value, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    ASSERT(strstr(value.output, "reftext") != NULL);
    ASSERT(strstr(value.output, "\\ref ") == NULL);
    ASSERT(strstr(value.output, "gen") == NULL);
    ASSERT(strstr(value.output, "sectionBoundary") == NULL);
    ASSERT(strstr(value.output, "optionalLineBreak") == NULL);
    ASSERT(strstr(value.output, "\\ms ") != NULL);
    ASSERT(strstr(value.output, "side") != NULL);
    ASSERT(strstr(value.output, "jump") != NULL);
    ASSERT(strstr(value.output, "\\va alt\\va*") != NULL);
    ASSERT(strstr(value.output, "\\vp pub\\vp*") != NULL);
    ASSERT(strstr(value.output, "\\ca altc\\ca*") != NULL);
    ASSERT(strstr(value.output, "\\f + \\ft auto\\f*") != NULL);
}

static void test_usfm_toc_level(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><toc level=\"2\">Short</toc>"
        "<c id=\"1\"/></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)COMPILE_LITERAL(&value, document, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK,
        (uint32_t)render_book(&value, 0, (uint32_t)sizeof(value.output),
            &length_bytes, &diag));
    ASSERT(strstr(value.output, "\\toc2 Short\n") != NULL);
}

// A level attribute wider than uint32_t is malformed data. It must fall back
// to the default marker instead of wrapping into a different toc number.
static void test_usfm_level_overflow_guard(void)
{
    fixture value;
    usfx_diag diag = {0};
    const char overflow[] = "<usfx><book id=\"GEN\">"
        "<toc level=\"99999999999\">Overflow</toc></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)COMPILE_LITERAL(&value, overflow, &diag));
    uint32_t length_bytes = 0;
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)render_book(&value, 0,
        (uint32_t)sizeof(value.output), &length_bytes, &diag));
    ASSERT_EQ((uint32_t)strlen("\\toc1 Overflow\n"), length_bytes);
    ASSERT(strcmp(value.output, "\\toc1 Overflow\n") == 0);

    // The largest representable level is still a valid marker suffix.
    const char maximum[] = "<usfx><book id=\"GEN\">"
        "<toc level=\"4294967295\">Max</toc></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)COMPILE_LITERAL(&value, maximum, &diag));
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)render_book(&value, 0,
        (uint32_t)sizeof(value.output), &length_bytes, &diag));
    ASSERT_EQ((uint32_t)strlen("\\toc4294967295 Max\n"), length_bytes);
    ASSERT(strcmp(value.output, "\\toc4294967295 Max\n") == 0);
}

// ---------------------------------------------------------------------------
// Differential golden.
// ---------------------------------------------------------------------------

typedef struct usfm_file {
    const char *code;
    const char *name;
} usfm_file;

static const usfm_file usfm_files[] = {
    { "1CH", "14-1CHeng-webbe.usfm" },
    { "1CO", "76-1COeng-webbe.usfm" },
    { "1ES", "54-1ESeng-webbe.usfm" },
    { "1JN", "92-1JNeng-webbe.usfm" },
    { "1KI", "12-1KIeng-webbe.usfm" },
    { "1MA", "52-1MAeng-webbe.usfm" },
    { "1PE", "90-1PEeng-webbe.usfm" },
    { "1SA", "10-1SAeng-webbe.usfm" },
    { "1TH", "82-1THeng-webbe.usfm" },
    { "1TI", "84-1TIeng-webbe.usfm" },
    { "2CH", "15-2CHeng-webbe.usfm" },
    { "2CO", "77-2COeng-webbe.usfm" },
    { "2ES", "58-2ESeng-webbe.usfm" },
    { "2JN", "93-2JNeng-webbe.usfm" },
    { "2KI", "13-2KIeng-webbe.usfm" },
    { "2MA", "53-2MAeng-webbe.usfm" },
    { "2PE", "91-2PEeng-webbe.usfm" },
    { "2SA", "11-2SAeng-webbe.usfm" },
    { "2TH", "83-2THeng-webbe.usfm" },
    { "2TI", "85-2TIeng-webbe.usfm" },
    { "3JN", "94-3JNeng-webbe.usfm" },
    { "3MA", "57-3MAeng-webbe.usfm" },
    { "4MA", "59-4MAeng-webbe.usfm" },
    { "ACT", "74-ACTeng-webbe.usfm" },
    { "AMO", "31-AMOeng-webbe.usfm" },
    { "BAR", "47-BAReng-webbe.usfm" },
    { "COL", "81-COLeng-webbe.usfm" },
    { "DAG", "66-DAGeng-webbe.usfm" },
    { "DAN", "28-DANeng-webbe.usfm" },
    { "DEU", "06-DEUeng-webbe.usfm" },
    { "ECC", "22-ECCeng-webbe.usfm" },
    { "EPH", "79-EPHeng-webbe.usfm" },
    { "ESG", "43-ESGeng-webbe.usfm" },
    { "EST", "18-ESTeng-webbe.usfm" },
    { "EXO", "03-EXOeng-webbe.usfm" },
    { "EZK", "27-EZKeng-webbe.usfm" },
    { "EZR", "16-EZReng-webbe.usfm" },
    { "FRT", "00-FRTeng-webbe.usfm" },
    { "GAL", "78-GALeng-webbe.usfm" },
    { "GEN", "02-GENeng-webbe.usfm" },
    { "GLO", "106-GLOeng-webbe.usfm" },
    { "HAB", "36-HABeng-webbe.usfm" },
    { "HAG", "38-HAGeng-webbe.usfm" },
    { "HEB", "88-HEBeng-webbe.usfm" },
    { "HOS", "29-HOSeng-webbe.usfm" },
    { "ISA", "24-ISAeng-webbe.usfm" },
    { "JAS", "89-JASeng-webbe.usfm" },
    { "JDG", "08-JDGeng-webbe.usfm" },
    { "JDT", "42-JDTeng-webbe.usfm" },
    { "JER", "25-JEReng-webbe.usfm" },
    { "JHN", "73-JHNeng-webbe.usfm" },
    { "JOB", "19-JOBeng-webbe.usfm" },
    { "JOL", "30-JOLeng-webbe.usfm" },
    { "JON", "33-JONeng-webbe.usfm" },
    { "JOS", "07-JOSeng-webbe.usfm" },
    { "JUD", "95-JUDeng-webbe.usfm" },
    { "LAM", "26-LAMeng-webbe.usfm" },
    { "LEV", "04-LEVeng-webbe.usfm" },
    { "LUK", "72-LUKeng-webbe.usfm" },
    { "MAL", "40-MALeng-webbe.usfm" },
    { "MAN", "55-MANeng-webbe.usfm" },
    { "MAT", "70-MATeng-webbe.usfm" },
    { "MIC", "34-MICeng-webbe.usfm" },
    { "MRK", "71-MRKeng-webbe.usfm" },
    { "NAM", "35-NAMeng-webbe.usfm" },
    { "NEH", "17-NEHeng-webbe.usfm" },
    { "NUM", "05-NUMeng-webbe.usfm" },
    { "OBA", "32-OBAeng-webbe.usfm" },
    { "PHM", "87-PHMeng-webbe.usfm" },
    { "PHP", "80-PHPeng-webbe.usfm" },
    { "PRO", "21-PROeng-webbe.usfm" },
    { "PS2", "56-PS2eng-webbe.usfm" },
    { "PSA", "20-PSAeng-webbe.usfm" },
    { "REV", "96-REVeng-webbe.usfm" },
    { "ROM", "75-ROMeng-webbe.usfm" },
    { "RUT", "09-RUTeng-webbe.usfm" },
    { "SIR", "46-SIReng-webbe.usfm" },
    { "SNG", "23-SNGeng-webbe.usfm" },
    { "TIT", "86-TITeng-webbe.usfm" },
    { "TOB", "41-TOBeng-webbe.usfm" },
    { "WIS", "45-WISeng-webbe.usfm" },
    { "ZEC", "39-ZECeng-webbe.usfm" },
    { "ZEP", "37-ZEPeng-webbe.usfm" },
};

static const char *usfm_file_for_code(const char *code)
{
    assert(code != NULL);
    for (uint32_t index = 0; index < (uint32_t)(sizeof(usfm_files) / sizeof(usfm_files[0]));
        index += 1) {
        if (strcmp(usfm_files[index].code, code) == 0) {
            return usfm_files[index].name;
        }
    }
    return NULL;
}

static const char *existing_path(const char *const *paths, uint32_t count)
{
    assert(paths != NULL);
    assert(count > 0);
    for (uint32_t index = 0; index < count; index += 1) {
        FILE *file = fopen(paths[index], "rb");
        if (file != NULL) {
            fclose(file);
            return paths[index];
        }
    }
    return NULL;
}

static char *read_bytes(const char *path, size_t *length_bytes_out)
{
    assert(path != NULL);
    assert(length_bytes_out != NULL);
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    long size = ftell(file);
    if (size <= 0 || (uint64_t)size > (uint64_t)USFX_INPUT_BYTES_MAX) {
        fclose(file);
        return NULL;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    char *bytes = malloc((size_t)size + 1);
    if (bytes == NULL) {
        fclose(file);
        return NULL;
    }
    if (fread(bytes, 1, (size_t)size, file) != (size_t)size) {
        free(bytes);
        fclose(file);
        return NULL;
    }
    fclose(file);
    bytes[size] = '\0';
    *length_bytes_out = (size_t)size;
    return bytes;
}

static bool is_note_field_at(const char *bytes, size_t length_bytes, size_t start_bytes)
{
    static const char *const names[] = {
        "fr", "fk", "fq", "fqa", "fl", "fv", "fw", "fp", "ft",
        "xo", "xt", "xk", "xq", "xot", "xnt", "xta", "xdc", "fdc",
    };
    assert(bytes != NULL);
    assert(start_bytes <= length_bytes);
    size_t end_bytes = start_bytes;
    while (end_bytes < length_bytes) {
        char byte = bytes[end_bytes];
        if (!((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z'))) {
            break;
        }
        end_bytes += 1;
    }
    size_t name_length_bytes = end_bytes - start_bytes;
    for (uint32_t index = 0; index < (uint32_t)(sizeof(names) / sizeof(names[0]));
        index += 1) {
        size_t candidate_length_bytes = strlen(names[index]);
        if (name_length_bytes == candidate_length_bytes
            && memcmp(bytes + start_bytes, names[index], name_length_bytes) == 0) {
            return true;
        }
    }
    return false;
}

static void normalize(const char *bytes, size_t length_bytes, char *target,
    size_t target_capacity)
{
    assert(bytes != NULL);
    assert(target != NULL);
    assert(target_capacity > 0);
    size_t target_bytes = 0;
    bool pending_space = false;
    for (size_t index = 0; index < length_bytes; index += 1) {
        char byte = bytes[index];
        if (byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n') {
            pending_space = true;
            continue;
        }
        if (byte == '\\' && index + 1 < length_bytes
            && is_note_field_at(bytes, length_bytes, index + 1)) {
            pending_space = false;
        }
        if (pending_space && target_bytes > 0 && target_bytes + 1 < target_capacity) {
            target[target_bytes] = ' ';
            target_bytes += 1;
        }
        pending_space = false;
        if (byte == '+' && index > 0 && bytes[index - 1] == '\\') {
            continue;
        }
        if (target_bytes + 1 < target_capacity) {
            target[target_bytes] = byte;
            target_bytes += 1;
        }
    }
    target[target_bytes] = '\0';
}

typedef struct golden_env {
    char *input;
    size_t input_length;
    usfx_record *records;
    char *pool;
    usfx_book_entry *books;
    usfx_chapter_entry *chapters;
    usfx_verse_entry *verses;
    usfx_compile_buffers buffers;
    usfx_doc doc;
    char *render_buffer;
    uint32_t render_capacity;
} golden_env;

static void golden_env_free(golden_env *env)
{
    assert(env != NULL);
    free(env->records);
    free(env->pool);
    free(env->books);
    free(env->chapters);
    free(env->verses);
    free(env->render_buffer);
    free(env->input);
    memset(env, 0, sizeof(env[0]));
}

static bool golden_env_allocate(golden_env *env, const char *usfx_path)
{
    assert(env != NULL);
    assert(usfx_path != NULL);
    memset(env, 0, sizeof(env[0]));
    env->input = read_bytes(usfx_path, &env->input_length);
    if (env->input == NULL) {
        return false;
    }
    uint64_t records_capacity_wide = (uint64_t)env->input_length / 2 + 16;
    uint64_t pool_capacity_wide = (uint64_t)env->input_length * 2 + 1024;
    if (records_capacity_wide > UINT32_MAX || pool_capacity_wide > UINT32_MAX) {
        golden_env_free(env);
        return false;
    }
    env->render_capacity = 16u * 1024u * 1024u;
    env->records = malloc((size_t)records_capacity_wide * sizeof(usfx_record));
    env->pool = malloc((size_t)pool_capacity_wide);
    env->books = malloc(256 * sizeof(usfx_book_entry));
    env->chapters = malloc(8192 * sizeof(usfx_chapter_entry));
    env->verses = malloc(131072 * sizeof(usfx_verse_entry));
    env->render_buffer = malloc(env->render_capacity);
    if (env->records == NULL || env->pool == NULL || env->books == NULL
        || env->chapters == NULL || env->verses == NULL
        || env->render_buffer == NULL) {
        golden_env_free(env);
        return false;
    }
    env->buffers.records = env->records;
    env->buffers.records_capacity = (uint32_t)records_capacity_wide;
    env->buffers.pool = env->pool;
    env->buffers.pool_capacity_bytes = (uint32_t)pool_capacity_wide;
    env->buffers.books = env->books;
    env->buffers.books_capacity = 256;
    env->buffers.chapters = env->chapters;
    env->buffers.chapters_capacity = 8192;
    env->buffers.verses = env->verses;
    env->buffers.verses_capacity = 131072;
    return true;
}

static bool golden_compare_texts(const char *code, char *render_buffer,
    uint32_t rendered_length, const char *reference, size_t reference_length,
    uint32_t *exact_count, uint32_t *normalized_count)
{
    assert(code != NULL);
    assert(render_buffer != NULL);
    assert(reference != NULL);
    assert(exact_count != NULL);
    assert(normalized_count != NULL);
    size_t normalized_capacity = (size_t)rendered_length + reference_length + 2;
    char *normalized_rendered = malloc(normalized_capacity);
    char *normalized_reference = malloc(normalized_capacity);
    if (normalized_rendered == NULL || normalized_reference == NULL) {
        free(normalized_rendered);
        free(normalized_reference);
        fprintf(stderr, "FAIL golden %s: out of memory\n", code);
        return false;
    }
    bool matched = true;
    if ((size_t)rendered_length == reference_length
        && memcmp(render_buffer, reference, reference_length) == 0) {
        *exact_count += 1;
    } else {
        normalize(render_buffer, rendered_length, normalized_rendered,
            normalized_capacity);
        normalize(reference, reference_length, normalized_reference,
            normalized_capacity);
        if (strcmp(normalized_rendered, normalized_reference) == 0) {
            *normalized_count += 1;
        } else {
            matched = false;
            size_t ours_length = strlen(normalized_rendered);
            size_t theirs_length = strlen(normalized_reference);
            size_t common_bytes = 0;
            while (common_bytes < ours_length && common_bytes < theirs_length
                && normalized_rendered[common_bytes]
                    == normalized_reference[common_bytes]) {
                common_bytes += 1;
            }
            size_t start_bytes = common_bytes > 100 ? common_bytes - 100 : 0;
            fprintf(stderr, "FAIL golden %s: differs at %zu\nOURS: %.*s\nREF:  %.*s\n",
                code, common_bytes,
                (int)(ours_length - start_bytes > 240 ? 240 : ours_length - start_bytes),
                normalized_rendered + start_bytes,
                (int)(theirs_length - start_bytes > 240
                    ? 240 : theirs_length - start_bytes),
                normalized_reference + start_bytes);
        }
    }
    free(normalized_rendered);
    free(normalized_reference);
    return matched;
}

static bool golden_compare_book(const usfx_doc *doc, uint32_t book_index,
    const char *usfm_directory, char *render_buffer, uint32_t render_capacity,
    uint32_t *exact_count, uint32_t *normalized_count)
{
    assert(doc != NULL);
    assert(usfm_directory != NULL);
    assert(render_buffer != NULL);
    assert(exact_count != NULL);
    assert(normalized_count != NULL);
    uint32_t code_offset = 0;
    uint32_t code_length = usfx_doc_book_code(doc, book_index, &code_offset);
    char code[8];
    assert(code_length < sizeof(code));
    memcpy(code, doc->pool + code_offset, code_length);
    code[code_length] = '\0';
    const char *file_name = usfm_file_for_code(code);
    if (file_name == NULL) {
        fprintf(stderr, "FAIL golden: no USFM file for %s\n", code);
        return false;
    }
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", usfm_directory, file_name);
    size_t reference_length = 0;
    char *reference = read_bytes(path, &reference_length);
    if (reference == NULL) {
        fprintf(stderr, "FAIL golden: cannot read %s\n", path);
        return false;
    }
    usfx_diag diag = {0};
    uint32_t rendered_length = 0;
    usfx_status status = usfx_render_usfm(doc, book_index, render_buffer,
        render_capacity, &rendered_length, &diag);
    if (status != USFX_OK) {
        fprintf(stderr, "FAIL golden %s: render status %u at record %u\n", code,
            (uint32_t)status, diag.byte_offset);
        free(reference);
        return false;
    }
    bool matched = golden_compare_texts(code, render_buffer, rendered_length,
        reference, reference_length, exact_count, normalized_count);
    free(reference);
    return matched;
}

static uint32_t golden_compare(const usfx_doc *doc, const char *usfm_directory,
    char *render_buffer, uint32_t render_capacity, uint32_t *exact_count,
    uint32_t *normalized_count)
{
    assert(doc != NULL);
    assert(usfm_directory != NULL);
    assert(render_buffer != NULL);
    assert(exact_count != NULL);
    assert(normalized_count != NULL);
    uint32_t failures = 0;
    *exact_count = 0;
    *normalized_count = 0;
    for (uint32_t book_index = 0; book_index < doc->book_count; book_index += 1) {
        if (!golden_compare_book(doc, book_index, usfm_directory, render_buffer,
                render_capacity, exact_count, normalized_count)) {
            failures += 1;
        }
    }
    return failures;
}

static void test_usfm_golden(void)
{
    static const char *const usfx_paths[] = {
        "cache/webbe/eng-webbe_usfx.xml",
        "../cache/webbe/eng-webbe_usfx.xml",
        "../../cache/webbe/eng-webbe_usfx.xml",
    };
    static const char *const directory_paths[] = {
        "cache/usfm",
        "../cache/usfm",
        "../../cache/usfm",
    };
    const char *usfx_path = existing_path(usfx_paths,
        (uint32_t)(sizeof(usfx_paths) / sizeof(usfx_paths[0])));
    if (usfx_path == NULL) {
        SKIP("cache/webbe/eng-webbe_usfx.xml is not present");
    }
    const char *usfm_directory = existing_path(directory_paths,
        (uint32_t)(sizeof(directory_paths) / sizeof(directory_paths[0])));
    if (usfm_directory == NULL) {
        SKIP("cache/usfm (unzipped eng-webbe_usfm.zip) is not present");
    }
    golden_env env;
    if (!golden_env_allocate(&env, usfx_path)) {
        SKIP("the golden fixture could not be read or allocated");
    }
    usfx_diag diag = {0};
    usfx_status status = usfx_compile(env.input, (uint32_t)env.input_length,
        &env.buffers, &env.doc, &diag);
    if (status != USFX_OK) {
        fprintf(stderr, "FAIL golden compile: %s at %u:%u offset %u\n",
            usfx_status_string(status), diag.line, diag.column, diag.byte_offset);
        golden_env_free(&env);
        ASSERT(false);
    }
    uint32_t exact_count = 0;
    uint32_t normalized_count = 0;
    uint32_t failures = golden_compare(&env.doc, usfm_directory, env.render_buffer,
        env.render_capacity, &exact_count, &normalized_count);
    uint32_t books = env.doc.book_count;
    printf("golden: books=%u exact=%u normalized=%u failures=%u\n", books,
        exact_count, normalized_count, failures);
    golden_env_free(&env);
    ASSERT_EQ(83u, books);
    ASSERT_EQ(0u, failures);
    ASSERT_EQ(83u, exact_count + normalized_count);
}

typedef void (*test_function)(void);

static const test_function tests[] = {
    test_usfm_sample_book,
    test_usfm_overflow_retry,
    test_usfm_control_replacement,
    test_usfm_rejects_unquotable_attribute,
    test_usfm_word_attribute_order,
    test_usfm_loss_list_and_note_caller,
    test_usfm_toc_level,
    test_usfm_level_overflow_guard,
    test_usfm_golden,
};

static void run_all_tests(void)
{
    test_count = (uint32_t)(sizeof(tests) / sizeof(tests[0]));
    for (uint32_t index = 0; index < test_count; index += 1) {
        tests[index]();
    }
}
