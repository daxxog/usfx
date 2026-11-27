// test_parser.c — C test suite for the usfx reader.
//
// GOAL: prove the public contract in src/usfx.h with exhaustive fixtures —
// both the positive space (valid USFX documents, exact event sequences) and
// the negative space (malformed input must return precise error codes with
// usable diagnostics, never crash).
//
// METHODOLOGY: each test embeds a small document, drives usfx_parse with a
// recording handler, and asserts on the recorded event log. Suites run
// in-process through usfx_test_main(); the exit code is the failure count.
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

#define ASSERT(condition)                                                                                            \
    do {                                                                                                             \
        if (!(condition)) {                                                                                          \
            fail(__FILE__, __LINE__, #condition);                                                                    \
            return;                                                                                                  \
        }                                                                                                            \
    } while (0)

#define ASSERT_EQ(expected, actual)                                                                                  \
    do {                                                                                                             \
        uint64_t expected_value_ = (uint64_t)(expected);                                                             \
        uint64_t actual_value_ = (uint64_t)(actual);                                                                 \
        if (expected_value_ != actual_value_) {                                                                      \
            fprintf(stderr, "FAIL %s:%d: expected %llu, got %llu (%s == %s)\n", __FILE__, __LINE__,                   \
                (unsigned long long)expected_value_, (unsigned long long)actual_value_, #expected, #actual);          \
            failure_count += 1;                                                                                      \
            return;                                                                                                  \
        }                                                                                                            \
    } while (0)

static void run_all_tests(void);

// Returns the number of failed tests; test/main.zig turns this into the
// process exit code (capped at 255 by truncation).
int usfx_test_main(void)
{
    run_all_tests();
    printf("%u tests, %u failures\n", test_count, failure_count);
    if (failure_count > 255) {
        failure_count = 255;
    }
    return (int)failure_count;
}

// ---------------------------------------------------------------------------
// Recorder: a bounded event log plus handlers that copy every span out of the
// parser's scratch storage, because scratch is only valid until the next event.
// ---------------------------------------------------------------------------

#define RECORDER_EVENT_MAX 256
#define RECORDER_TEXT_BYTES_MAX 512
#define RECORDER_ATTR_BYTES_MAX 64

typedef enum recorded_kind {
    RECORDED_ELEMENT_START = 1,
    RECORDED_ELEMENT_END = 2,
    RECORDED_TEXT = 3,
    RECORDED_COMMENT = 4,
} recorded_kind;

typedef struct recorded_attr {
    uint32_t name;
    uint32_t value_length_bytes;
    char value[RECORDER_ATTR_BYTES_MAX];
} recorded_attr;

typedef struct recorded_event {
    uint32_t kind;
    uint32_t element;
    uint32_t attr_count;
    recorded_attr attrs[USFX_ATTRS_MAX];
    uint32_t text_length_bytes;
    char text[RECORDER_TEXT_BYTES_MAX];
} recorded_event;

typedef struct recorder {
    recorded_event events[RECORDER_EVENT_MAX];
    uint32_t event_count;
    uint32_t position_count;
    uint32_t position_offset_bytes[RECORDER_EVENT_MAX];
    uint32_t position_line[RECORDER_EVENT_MAX];
    uint32_t position_column[RECORDER_EVENT_MAX];
    uint32_t positions_pending;
    bool position_order_ok;
    bool event_overflow;
    bool text_overflow;
    bool attr_overflow;
} recorder;

// Every event handler must see exactly one position callback first. Recording
// a violation (rather than asserting) lets the test report a normal failure.
static void recorder_event_begin(recorder *record)
{
    assert(record != NULL);
    if (record->positions_pending != 1) {
        record->position_order_ok = false;
    }
    record->positions_pending = 0;
}

static void recorder_on_event_position(void *context, uint32_t line, uint32_t column,
    uint32_t byte_offset)
{
    assert(context != NULL);
    assert(line >= 1);
    assert(column >= 1);
    recorder *record = context;
    if (record->positions_pending != 0) {
        record->position_order_ok = false;
    }
    record->positions_pending = 1;
    if (record->position_count >= RECORDER_EVENT_MAX) {
        record->position_order_ok = false;
        return;
    }
    uint32_t index = record->position_count;
    record->position_offset_bytes[index] = byte_offset;
    record->position_line[index] = line;
    record->position_column[index] = column;
    record->position_count += 1;
}

// Copy a span and return its true source length, so a truncation is visible to
// the comparison helpers instead of silently comparing a prefix.
static uint32_t recorder_copy(char *target, uint32_t target_capacity, const char *source,
    uint32_t source_length_bytes)
{
    assert(target != NULL);
    assert(target_capacity > 0);
    assert(source != NULL || source_length_bytes == 0);
    uint32_t copy_length_bytes = source_length_bytes;
    if (copy_length_bytes > target_capacity) {
        copy_length_bytes = target_capacity;
    }
    if (copy_length_bytes > 0) {
        memcpy(target, source, copy_length_bytes);
    }
    return source_length_bytes;
}

static recorded_event *recorder_push(recorder *record, uint32_t kind)
{
    assert(record != NULL);
    assert(kind >= RECORDED_ELEMENT_START);
    if (record->event_count >= RECORDER_EVENT_MAX) {
        record->event_overflow = true;
        return NULL;
    }
    recorded_event *event = &record->events[record->event_count];
    record->event_count += 1;
    *event = (recorded_event){0};
    event->kind = kind;
    return event;
}

static void recorder_on_element_start(void *context, uint32_t element,
    const usfx_attr *attrs, uint32_t attr_count)
{
    assert(context != NULL);
    assert(attrs != NULL || attr_count == 0);
    recorder *record = context;
    recorder_event_begin(record);
    if (attr_count > USFX_ATTRS_MAX) {
        record->attr_overflow = true;
        return;
    }
    recorded_event *event = recorder_push(record, RECORDED_ELEMENT_START);
    if (event == NULL) {
        return;
    }
    event->element = element;
    event->attr_count = attr_count;
    for (uint32_t index = 0; index < attr_count; index += 1) {
        event->attrs[index].name = attrs[index].name;
        event->attrs[index].value_length_bytes = recorder_copy(
            event->attrs[index].value, (uint32_t)sizeof(event->attrs[index].value),
            attrs[index].value_bytes, attrs[index].value_length_bytes);
    }
}

static void recorder_on_element_end(void *context, uint32_t element)
{
    assert(context != NULL);
    recorder *record = context;
    recorder_event_begin(record);
    recorded_event *event = recorder_push(record, RECORDED_ELEMENT_END);
    if (event == NULL) {
        return;
    }
    event->element = element;
}

static void recorder_on_text(void *context, const char *bytes, uint32_t length_bytes)
{
    assert(context != NULL);
    assert(bytes != NULL || length_bytes == 0);
    recorder *record = context;
    recorder_event_begin(record);
    recorded_event *event = recorder_push(record, RECORDED_TEXT);
    if (event == NULL) {
        return;
    }
    event->text_length_bytes = recorder_copy(event->text,
        (uint32_t)sizeof(event->text), bytes, length_bytes);
    if (length_bytes > (uint32_t)sizeof(event->text)) {
        record->text_overflow = true;
    }
}

static void recorder_on_comment(void *context, const char *bytes, uint32_t length_bytes)
{
    assert(context != NULL);
    assert(bytes != NULL || length_bytes == 0);
    recorder *record = context;
    recorder_event_begin(record);
    recorded_event *event = recorder_push(record, RECORDED_COMMENT);
    if (event == NULL) {
        return;
    }
    event->text_length_bytes = recorder_copy(event->text,
        (uint32_t)sizeof(event->text), bytes, length_bytes);
    if (length_bytes > (uint32_t)sizeof(event->text)) {
        record->text_overflow = true;
    }
}

static usfx_status recorder_parse(recorder *record, const char *bytes,
    uint32_t length_bytes, usfx_diag *diag)
{
    assert(record != NULL);
    assert(bytes != NULL || length_bytes == 0);
    record->event_count = 0;
    record->position_count = 0;
    record->positions_pending = 0;
    record->position_order_ok = true;
    record->event_overflow = false;
    record->text_overflow = false;
    record->attr_overflow = false;
    usfx_handlers handlers;
    handlers.context = record;
    handlers.on_element_start = recorder_on_element_start;
    handlers.on_element_end = recorder_on_element_end;
    handlers.on_text = recorder_on_text;
    handlers.on_comment = recorder_on_comment;
    handlers.on_event_position = recorder_on_event_position;
    return usfx_parse(bytes, length_bytes, &handlers, diag);
}

#define PARSE_LITERAL(record, literal, diag) \
    recorder_parse((record), (literal), (uint32_t)(sizeof(literal) - 1), (diag))

static bool recorder_start_is(const recorder *record, uint32_t index, uint32_t element)
{
    assert(record != NULL);
    assert(element < USFX_ELEMENT_COUNT);
    if (index >= record->event_count) {
        return false;
    }
    const recorded_event *event = &record->events[index];
    if (event->kind != RECORDED_ELEMENT_START) {
        return false;
    }
    return event->element == element;
}

static bool recorder_end_is(const recorder *record, uint32_t index, uint32_t element)
{
    assert(record != NULL);
    assert(element < USFX_ELEMENT_COUNT);
    if (index >= record->event_count) {
        return false;
    }
    const recorded_event *event = &record->events[index];
    if (event->kind != RECORDED_ELEMENT_END) {
        return false;
    }
    return event->element == element;
}

static bool recorder_text_is(const recorder *record, uint32_t index, const char *bytes,
    uint32_t length_bytes)
{
    assert(record != NULL);
    assert(bytes != NULL || length_bytes == 0);
    if (index >= record->event_count) {
        return false;
    }
    const recorded_event *event = &record->events[index];
    if (event->kind != RECORDED_TEXT) {
        return false;
    }
    if (event->text_length_bytes != length_bytes) {
        return false;
    }
    if (length_bytes > (uint32_t)sizeof(event->text)) {
        return false;
    }
    if (length_bytes == 0) {
        return true;
    }
    return memcmp(event->text, bytes, length_bytes) == 0;
}

static bool recorder_comment_is(const recorder *record, uint32_t index, const char *bytes,
    uint32_t length_bytes)
{
    assert(record != NULL);
    assert(bytes != NULL || length_bytes == 0);
    if (index >= record->event_count) {
        return false;
    }
    const recorded_event *event = &record->events[index];
    if (event->kind != RECORDED_COMMENT) {
        return false;
    }
    if (event->text_length_bytes != length_bytes) {
        return false;
    }
    if (length_bytes > (uint32_t)sizeof(event->text)) {
        return false;
    }
    if (length_bytes == 0) {
        return true;
    }
    return memcmp(event->text, bytes, length_bytes) == 0;
}

static bool recorder_attr_count_is(const recorder *record, uint32_t index, uint32_t expected)
{
    assert(record != NULL);
    if (index >= record->event_count) {
        return false;
    }
    return record->events[index].attr_count == expected;
}

static bool recorder_attr_is(const recorder *record, uint32_t event_index,
    uint32_t attr_index, uint32_t attribute, const char *value_bytes,
    uint32_t value_length_bytes)
{
    assert(record != NULL);
    assert(value_bytes != NULL || value_length_bytes == 0);
    if (event_index >= record->event_count) {
        return false;
    }
    const recorded_event *event = &record->events[event_index];
    if (attr_index >= event->attr_count) {
        return false;
    }
    const recorded_attr *attr = &event->attrs[attr_index];
    if (attr->name != attribute) {
        return false;
    }
    if (attr->value_length_bytes != value_length_bytes) {
        return false;
    }
    if (value_length_bytes > (uint32_t)sizeof(attr->value)) {
        return false;
    }
    if (value_length_bytes == 0) {
        return true;
    }
    return memcmp(attr->value, value_bytes, value_length_bytes) == 0;
}

#define ASSERT_TEXT(record, index, literal) \
    ASSERT(recorder_text_is(&(record), (index), (literal), (uint32_t)(sizeof(literal) - 1)))

#define ASSERT_COMMENT(record, index, literal) \
    ASSERT(recorder_comment_is(&(record), (index), (literal), (uint32_t)(sizeof(literal) - 1)))

#define ASSERT_ATTR(record, event_index, attr_index, attribute, literal) \
    ASSERT(recorder_attr_is(&(record), (event_index), (attr_index), (attribute), (literal), \
        (uint32_t)(sizeof(literal) - 1)))

// Shared negative-path helper: exact status, exact element, and a diagnostic
// that can be printed without overflowing the line or column ranges.
static bool parse_fails_at(const char *document, uint32_t length_bytes,
    usfx_status expected_status, uint32_t expected_element, uint32_t expected_offset_bytes)
{
    assert(document != NULL);
    recorder record;
    usfx_diag diag = {0};
    usfx_status status = recorder_parse(&record, document, length_bytes, &diag);
    if ((uint32_t)status != (uint32_t)expected_status) {
        fprintf(stderr, "FAIL expected status %u, got %u at offset %u (%s)\n",
            (uint32_t)expected_status, (uint32_t)status, diag.byte_offset,
            usfx_status_string(status));
        return false;
    }
    if (diag.element != expected_element) {
        fprintf(stderr, "FAIL expected element %u, got %u\n", expected_element, diag.element);
        return false;
    }
    if (diag.line < 1 || diag.column < 1) {
        fprintf(stderr, "FAIL diagnostic line/column not 1-based\n");
        return false;
    }
    if (diag.byte_offset != expected_offset_bytes) {
        fprintf(stderr, "FAIL expected offset %u, got %u\n", expected_offset_bytes,
            diag.byte_offset);
        return false;
    }
    return true;
}

static bool parse_fails(const char *document, uint32_t length_bytes,
    usfx_status expected_status, uint32_t expected_element)
{
    assert(document != NULL);
    recorder record;
    usfx_diag diag = {0};
    usfx_status status = recorder_parse(&record, document, length_bytes, &diag);
    if ((uint32_t)status != (uint32_t)expected_status) {
        fprintf(stderr, "FAIL expected status %u, got %u (%s)\n",
            (uint32_t)expected_status, (uint32_t)status, usfx_status_string(status));
        return false;
    }
    if (diag.element != expected_element) {
        fprintf(stderr, "FAIL expected element %u, got %u\n", expected_element, diag.element);
        return false;
    }
    if (diag.line < 1 || diag.column < 1) {
        fprintf(stderr, "FAIL diagnostic line/column not 1-based\n");
        return false;
    }
    if (diag.byte_offset > length_bytes) {
        fprintf(stderr, "FAIL diagnostic offset %u beyond input length %u\n",
            diag.byte_offset, length_bytes);
        return false;
    }
    return true;
}

#define ASSERT_FAILS_AT(literal, expected_status, expected_element, expected_offset) \
    ASSERT(parse_fails_at((literal), (uint32_t)(sizeof(literal) - 1), (expected_status), \
        (expected_element), (expected_offset)))

#define ASSERT_FAILS(literal, expected_status, expected_element) \
    ASSERT(parse_fails((literal), (uint32_t)(sizeof(literal) - 1), (expected_status), \
        (expected_element)))

// ---------------------------------------------------------------------------
// Vocabulary.
// ---------------------------------------------------------------------------

static void test_status_strings_are_defined(void)
{
    ASSERT_EQ(strlen("USFX_OK"), strlen(usfx_status_string(USFX_OK)));
    ASSERT(strcmp(usfx_status_string(USFX_OK), "USFX_OK") == 0);
    for (uint32_t status = 0; status <= (uint32_t)USFX_ERR_SEARCH_VERSE_OVERFLOW; status += 1) {
        const char *description = usfx_status_string(status);
        ASSERT(description != NULL);
        ASSERT(description[0] != '\0');
    }
    ASSERT(strcmp(usfx_status_string(9999), "USFX_UNKNOWN_STATUS") == 0);
}

static void test_vocabulary_lookup_round_trip(void)
{
    ASSERT_EQ((uint32_t)USFX_ELEMENT_COUNT, 116);
    ASSERT_EQ((uint32_t)USFX_ATTRIBUTE_COUNT, 27);
    for (uint32_t element = 1; element < (uint32_t)USFX_ELEMENT_COUNT; element += 1) {
        const char *name = usfx_element_name(element);
        ASSERT(name != NULL);
        ASSERT(strcmp(name, "?") != 0);
        ASSERT_EQ(element, usfx_element_lookup(name, (uint32_t)strlen(name)));
    }
    for (uint32_t attribute = 1; attribute < (uint32_t)USFX_ATTRIBUTE_COUNT; attribute += 1) {
        const char *name = usfx_attribute_name(attribute);
        ASSERT(name != NULL);
        ASSERT(strcmp(name, "?") != 0);
        ASSERT_EQ(attribute, usfx_attribute_lookup(name, (uint32_t)strlen(name)));
    }
    ASSERT(strcmp(usfx_element_name(USFX_ELEMENT_NONE), "null") == 0);
    ASSERT(strcmp(usfx_attribute_name(USFX_ATTRIBUTE_NONE), "null") == 0);
    ASSERT(strcmp(usfx_element_name(USFX_ELEMENT_COUNT), "?") == 0);
    ASSERT(strcmp(usfx_attribute_name(USFX_ATTRIBUTE_COUNT), "?") == 0);
    ASSERT_EQ((uint32_t)USFX_ELEMENT_NONE, usfx_element_lookup("bogus", 5));
    ASSERT_EQ((uint32_t)USFX_ELEMENT_NONE, usfx_element_lookup("", 0));
    ASSERT_EQ((uint32_t)USFX_ATTRIBUTE_NONE, usfx_attribute_lookup("bogus", 5));
    ASSERT_EQ((uint32_t)USFX_ATTRIBUTE_NONE, usfx_attribute_lookup("", 0));
    ASSERT_EQ((uint32_t)USFX_ELEMENT_USFX, usfx_element_lookup("usfx", 4));
    ASSERT_EQ((uint32_t)USFX_ELEMENT_TOC, usfx_element_lookup("toc", 3));
    ASSERT_EQ((uint32_t)USFX_ATTRIBUTE_CALLER, usfx_attribute_lookup("caller", 6));
    ASSERT_EQ((uint32_t)USFX_ATTRIBUTE_LINK_TITLE, usfx_attribute_lookup("link-title", 10));
    ASSERT_EQ((uint32_t)USFX_ATTRIBUTE_X_MORPH, usfx_attribute_lookup("x-morph", 7));
}

// ---------------------------------------------------------------------------
// Positive space.
// ---------------------------------------------------------------------------

static void test_parse_empty_root(void)
{
    recorder record;
    usfx_diag diag = {0};
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, "<usfx/>", &diag));
    ASSERT_EQ(2u, record.event_count);
    ASSERT(recorder_start_is(&record, 0, USFX_ELEMENT_USFX));
    ASSERT(recorder_attr_count_is(&record, 0, 0));
    ASSERT(recorder_end_is(&record, 1, USFX_ELEMENT_USFX));
    ASSERT(!record.event_overflow);
}

static void test_parse_real_fixture_prefix(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<usfx xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\""
        " xsi:noNamespaceSchemaLocation=\"https://eBible.org/usfx.xsd\">"
        "<languageCode>eng</languageCode>"
        "<book id=\"FRT\"><id id=\"FRT\">Preface\n</id><h>Preface\n</h>"
        "<toc level=\"1\">Preface\n</toc>"
        "<p sfm=\"mt\" style=\"mt1\">Preface to the World English Bible\n</p>"
        "</book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)recorder_parse(&record, document,
        (uint32_t)sizeof(document) - 1, &diag));
    ASSERT_EQ(19u, record.event_count);
    ASSERT(recorder_start_is(&record, 0, USFX_ELEMENT_USFX));
    ASSERT(recorder_attr_count_is(&record, 0, 0));
    ASSERT(recorder_start_is(&record, 1, USFX_ELEMENT_LANGUAGECODE));
    ASSERT_TEXT(record, 2, "eng");
    ASSERT(recorder_end_is(&record, 3, USFX_ELEMENT_LANGUAGECODE));
    ASSERT(recorder_start_is(&record, 4, USFX_ELEMENT_BOOK));
    ASSERT_ATTR(record, 4, 0, USFX_ATTRIBUTE_ID, "FRT");
    ASSERT(recorder_start_is(&record, 5, USFX_ELEMENT_ID));
    ASSERT_ATTR(record, 5, 0, USFX_ATTRIBUTE_ID, "FRT");
    ASSERT_TEXT(record, 6, "Preface\n");
    ASSERT(recorder_start_is(&record, 11, USFX_ELEMENT_TOC));
    ASSERT_ATTR(record, 11, 0, USFX_ATTRIBUTE_LEVEL, "1");
    ASSERT(recorder_start_is(&record, 14, USFX_ELEMENT_P));
    ASSERT_ATTR(record, 14, 0, USFX_ATTRIBUTE_SFM, "mt");
    ASSERT_ATTR(record, 14, 1, USFX_ATTRIBUTE_STYLE, "mt1");
    ASSERT_TEXT(record, 15, "Preface to the World English Bible\n");
    ASSERT(recorder_end_is(&record, 18, USFX_ELEMENT_USFX));
    ASSERT(!record.event_overflow);
}

static void test_parse_verses_and_empty_elements(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><c id=\"1\"/>"
        "<v id=\"1\" bcv=\"GEN.1.1\">In the beginning</v><ve/><b/>"
        "</book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT_EQ(13u, record.event_count);
    ASSERT(recorder_start_is(&record, 0, USFX_ELEMENT_USFX));
    ASSERT(recorder_start_is(&record, 1, USFX_ELEMENT_BOOK));
    ASSERT(recorder_start_is(&record, 2, USFX_ELEMENT_C));
    ASSERT_ATTR(record, 2, 0, USFX_ATTRIBUTE_ID, "1");
    ASSERT(recorder_end_is(&record, 3, USFX_ELEMENT_C));
    ASSERT(recorder_start_is(&record, 4, USFX_ELEMENT_V));
    ASSERT_ATTR(record, 4, 0, USFX_ATTRIBUTE_ID, "1");
    ASSERT_ATTR(record, 4, 1, USFX_ATTRIBUTE_BCV, "GEN.1.1");
    ASSERT_TEXT(record, 5, "In the beginning");
    ASSERT(recorder_end_is(&record, 6, USFX_ELEMENT_V));
    ASSERT(recorder_start_is(&record, 7, USFX_ELEMENT_VE));
    ASSERT(recorder_end_is(&record, 8, USFX_ELEMENT_VE));
    ASSERT(recorder_start_is(&record, 9, USFX_ELEMENT_B));
    ASSERT(recorder_end_is(&record, 10, USFX_ELEMENT_B));
    ASSERT(recorder_end_is(&record, 12, USFX_ELEMENT_USFX));
}

static void test_parse_footnote_and_cross_reference(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><p>"
        "<f caller=\"+\"><fr>1:0</fr><ft>Christ means Anointed One.</ft></f>"
        "</p><x><xo>Gen 1:1</xo><xt>1:1</xt></x></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT_EQ(22u, record.event_count);
    ASSERT(recorder_start_is(&record, 3, USFX_ELEMENT_F));
    ASSERT_ATTR(record, 3, 0, USFX_ATTRIBUTE_CALLER, "+");
    ASSERT(recorder_start_is(&record, 4, USFX_ELEMENT_FR));
    ASSERT_TEXT(record, 5, "1:0");
    ASSERT(recorder_end_is(&record, 6, USFX_ELEMENT_FR));
    ASSERT(recorder_start_is(&record, 7, USFX_ELEMENT_FT));
    ASSERT_TEXT(record, 8, "Christ means Anointed One.");
    ASSERT(recorder_end_is(&record, 10, USFX_ELEMENT_F));
    ASSERT(recorder_start_is(&record, 12, USFX_ELEMENT_X));
    ASSERT(recorder_start_is(&record, 13, USFX_ELEMENT_XO));
    ASSERT_TEXT(record, 14, "Gen 1:1");
    ASSERT(recorder_start_is(&record, 16, USFX_ELEMENT_XT));
    ASSERT_TEXT(record, 17, "1:1");
    ASSERT(recorder_end_is(&record, 21, USFX_ELEMENT_USFX));
}

static void test_parse_tables_and_milestones(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><table><tr><th>Name</th>"
        "<tc>Value</tc></tr></table><b/>"
        "<milestone sfm=\"ms\" level=\"2\"/><rem>note</rem>"
        "<generated>gen</generated></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT_EQ(24u, record.event_count);
    ASSERT(recorder_start_is(&record, 2, USFX_ELEMENT_TABLE));
    ASSERT(recorder_start_is(&record, 3, USFX_ELEMENT_TR));
    ASSERT(recorder_start_is(&record, 4, USFX_ELEMENT_TH));
    ASSERT_TEXT(record, 5, "Name");
    ASSERT(recorder_start_is(&record, 7, USFX_ELEMENT_TC));
    ASSERT_TEXT(record, 8, "Value");
    ASSERT(recorder_start_is(&record, 12, USFX_ELEMENT_B));
    ASSERT(recorder_end_is(&record, 13, USFX_ELEMENT_B));
    ASSERT(recorder_start_is(&record, 14, USFX_ELEMENT_MILESTONE));
    ASSERT_ATTR(record, 14, 0, USFX_ATTRIBUTE_SFM, "ms");
    ASSERT_ATTR(record, 14, 1, USFX_ATTRIBUTE_LEVEL, "2");
    ASSERT(recorder_start_is(&record, 16, USFX_ELEMENT_REM));
    ASSERT_TEXT(record, 17, "note");
    ASSERT(recorder_start_is(&record, 19, USFX_ELEMENT_GENERATED));
    ASSERT_TEXT(record, 20, "gen");
    ASSERT(recorder_end_is(&record, 23, USFX_ELEMENT_USFX));
}

static void test_parse_attribute_quote_styles_and_empty_values(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id='GEN'><p sfm=\"mt\" style='mt1'>"
        "<w gloss='' lemma=\"\">word</w></p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT(recorder_start_is(&record, 1, USFX_ELEMENT_BOOK));
    ASSERT_ATTR(record, 1, 0, USFX_ATTRIBUTE_ID, "GEN");
    ASSERT(recorder_start_is(&record, 2, USFX_ELEMENT_P));
    ASSERT_ATTR(record, 2, 0, USFX_ATTRIBUTE_SFM, "mt");
    ASSERT_ATTR(record, 2, 1, USFX_ATTRIBUTE_STYLE, "mt1");
    ASSERT(recorder_start_is(&record, 3, USFX_ELEMENT_W));
    ASSERT_ATTR(record, 3, 0, USFX_ATTRIBUTE_GLOSS, "");
    ASSERT_ATTR(record, 3, 1, USFX_ATTRIBUTE_LEMMA, "");
    ASSERT_TEXT(record, 4, "word");
}

static void test_parse_comments(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<!--top--><usfx><!--a--><book id=\"GEN\"><!--b-->"
        "<p>text</p><!--c--></book></usfx><!--bottom-->";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT_EQ(12u, record.event_count);
    ASSERT_COMMENT(record, 0, "top");
    ASSERT(recorder_start_is(&record, 1, USFX_ELEMENT_USFX));
    ASSERT_COMMENT(record, 2, "a");
    ASSERT(recorder_start_is(&record, 3, USFX_ELEMENT_BOOK));
    ASSERT_COMMENT(record, 4, "b");
    ASSERT(recorder_start_is(&record, 5, USFX_ELEMENT_P));
    ASSERT_TEXT(record, 6, "text");
    ASSERT(recorder_end_is(&record, 7, USFX_ELEMENT_P));
    ASSERT_COMMENT(record, 8, "c");
    ASSERT(recorder_end_is(&record, 9, USFX_ELEMENT_BOOK));
    ASSERT(recorder_end_is(&record, 10, USFX_ELEMENT_USFX));
    ASSERT_COMMENT(record, 11, "bottom");
}

static void test_parse_cdata(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<usfx><book id=\"GEN\"><p>"
        "<![CDATA[a < b & c]]></p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT_EQ(7u, record.event_count);
    ASSERT_TEXT(record, 3, "a < b & c");
    ASSERT(recorder_end_is(&record, 6, USFX_ELEMENT_USFX));
}

static void test_parse_entity_decoding_in_text(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] =
        "<usfx><p>&amp;&lt;&gt;&quot;&apos;&#65;&#x42;&#x1F600;</p></usfx>";
    static const char expected[] = "&<>\"'AB\xF0\x9F\x98\x80";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT_EQ(5u, record.event_count);
    ASSERT(recorder_text_is(&record, 2, expected, (uint32_t)sizeof(expected) - 1));
    ASSERT_EQ((uint32_t)sizeof(expected) - 1, record.events[2].text_length_bytes);
}

static void test_parse_attribute_values_stay_raw(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<usfx><p sfm=\"a&amp;b\">x&amp;y</p></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT(recorder_start_is(&record, 1, USFX_ELEMENT_P));
    ASSERT_ATTR(record, 1, 0, USFX_ATTRIBUTE_SFM, "a&amp;b");
    ASSERT_TEXT(record, 2, "x&y");
}

static void test_parse_multiline_text(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<usfx><p>line one\nline two\n</p></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT_TEXT(record, 2, "line one\nline two\n");
}

static void test_parse_namespace_attributes_on_root(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<usfx xmlns=\"default\" xmlns:xsi=\"schema-instance\""
        " xsi:noNamespaceSchemaLocation=\"usfx.xsd\"><p/></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT(recorder_start_is(&record, 0, USFX_ELEMENT_USFX));
    ASSERT(recorder_attr_count_is(&record, 0, 0));
    ASSERT(recorder_start_is(&record, 1, USFX_ELEMENT_P));
    ASSERT(recorder_end_is(&record, 3, USFX_ELEMENT_USFX));
}

static void test_parse_character_style_nesting(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<usfx><p><w sfm=\"w\" lemma=\"word\">"
        "<nd><qt>quote</qt></nd></w></p></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT_EQ(11u, record.event_count);
    ASSERT(recorder_start_is(&record, 2, USFX_ELEMENT_W));
    ASSERT_ATTR(record, 2, 0, USFX_ATTRIBUTE_SFM, "w");
    ASSERT_ATTR(record, 2, 1, USFX_ATTRIBUTE_LEMMA, "word");
    ASSERT(recorder_start_is(&record, 3, USFX_ELEMENT_ND));
    ASSERT(recorder_start_is(&record, 4, USFX_ELEMENT_QT));
    ASSERT_TEXT(record, 5, "quote");
    ASSERT(recorder_end_is(&record, 6, USFX_ELEMENT_QT));
    ASSERT(recorder_end_is(&record, 7, USFX_ELEMENT_ND));
    ASSERT(recorder_end_is(&record, 8, USFX_ELEMENT_W));
}

static void test_parse_comment_handler_is_optional(void)
{
    recorder record = {0};
    usfx_diag diag = {0};
    usfx_handlers handlers;
    handlers.context = &record;
    handlers.on_element_start = recorder_on_element_start;
    handlers.on_element_end = recorder_on_element_end;
    handlers.on_text = recorder_on_text;
    handlers.on_comment = NULL;
    handlers.on_event_position = NULL;
    const char document[] = "<usfx><!--skip--><p>x</p></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)usfx_parse(document,
        (uint32_t)sizeof(document) - 1, &handlers, &diag));
    ASSERT_EQ(5u, record.event_count);
    ASSERT(recorder_text_is(&record, 2, "x", 1));
}

static void test_parse_reports_event_positions(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] = "<usfx>\n<!--c--><p>x&amp;y</p>\n</usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT_EQ(8u, record.event_count);
    ASSERT_EQ(8u, record.position_count);
    ASSERT(record.position_order_ok);
    ASSERT_EQ(0u, record.positions_pending);

    ASSERT_EQ(0u, record.position_offset_bytes[0]);
    ASSERT_EQ(1u, record.position_line[0]);
    ASSERT_EQ(1u, record.position_column[0]);

    // The newline after <usfx> is its own text run.
    ASSERT_EQ(6u, record.position_offset_bytes[1]);
    ASSERT_EQ(1u, record.position_line[1]);
    ASSERT_EQ(7u, record.position_column[1]);

    ASSERT_EQ(7u, record.position_offset_bytes[2]);
    ASSERT_EQ(2u, record.position_line[2]);
    ASSERT_EQ(1u, record.position_column[2]);

    ASSERT_EQ(15u, record.position_offset_bytes[3]);
    ASSERT_EQ(2u, record.position_line[3]);
    ASSERT_EQ(9u, record.position_column[3]);

    // Entity-bearing text reports the run start, not the '&'.
    ASSERT_EQ(18u, record.position_offset_bytes[4]);
    ASSERT_EQ(2u, record.position_line[4]);
    ASSERT_EQ(12u, record.position_column[4]);

    ASSERT_EQ(25u, record.position_offset_bytes[5]);
    ASSERT_EQ(2u, record.position_line[5]);
    ASSERT_EQ(19u, record.position_column[5]);

    ASSERT_EQ(29u, record.position_offset_bytes[6]);
    ASSERT_EQ(2u, record.position_line[6]);
    ASSERT_EQ(23u, record.position_column[6]);

    ASSERT_EQ(30u, record.position_offset_bytes[7]);
    ASSERT_EQ(3u, record.position_line[7]);
    ASSERT_EQ(1u, record.position_column[7]);
}

static void test_parse_self_closed_positions(void)
{
    recorder record;
    usfx_diag diag = {0};
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, "<usfx><b/></usfx>", &diag));
    ASSERT_EQ(4u, record.event_count);
    ASSERT_EQ(4u, record.position_count);
    ASSERT(record.position_order_ok);
    ASSERT_EQ(6u, record.position_offset_bytes[1]);
    ASSERT_EQ(6u, record.position_offset_bytes[2]);
}

static void test_parse_event_order(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] =
        "<usfx><book id=\"GEN\"><p>one<!--mid-->two</p></book></usfx>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT_EQ(9u, record.event_count);
    ASSERT(recorder_start_is(&record, 0, USFX_ELEMENT_USFX));
    ASSERT(recorder_start_is(&record, 1, USFX_ELEMENT_BOOK));
    ASSERT(recorder_start_is(&record, 2, USFX_ELEMENT_P));
    ASSERT_TEXT(record, 3, "one");
    ASSERT_COMMENT(record, 4, "mid");
    ASSERT_TEXT(record, 5, "two");
    ASSERT(recorder_end_is(&record, 6, USFX_ELEMENT_P));
    ASSERT(recorder_end_is(&record, 7, USFX_ELEMENT_BOOK));
    ASSERT(recorder_end_is(&record, 8, USFX_ELEMENT_USFX));
}

// ---------------------------------------------------------------------------
// Negative space: exact status, exact element, usable position.
// ---------------------------------------------------------------------------

static void test_parse_rejects_unknown_element(void)
{
    ASSERT_FAILS_AT("<usfx><bogus/></usfx>", USFX_ERR_UNKNOWN_ELEMENT, USFX_ELEMENT_NONE, 7);
    ASSERT_FAILS_AT("<usfx><QT/></usfx>", USFX_ERR_UNKNOWN_ELEMENT, USFX_ELEMENT_NONE, 7);
    ASSERT_FAILS_AT("<usfx><zz/></usfx>", USFX_ERR_UNKNOWN_ELEMENT, USFX_ELEMENT_NONE, 7);
}

static void test_parse_rejects_unknown_attribute(void)
{
    ASSERT_FAILS_AT("<usfx bogus=\"1\"/>", USFX_ERR_UNKNOWN_ATTRIBUTE, USFX_ELEMENT_USFX, 6);
    ASSERT_FAILS_AT("<usfx><p bogus=\"1\"/></usfx>", USFX_ERR_UNKNOWN_ATTRIBUTE,
        USFX_ELEMENT_P, 9);
}

static void test_parse_rejects_depth_overflow(void)
{
    char document[512];
    uint32_t length_bytes = 0;
    const char opener[] = "<usfx>";
    memcpy(document, opener, sizeof(opener) - 1);
    length_bytes += (uint32_t)sizeof(opener) - 1;
    for (uint32_t depth = 0; depth <= USFX_DEPTH_MAX; depth += 1) {
        const char element[] = "<qt>";
        memcpy(document + length_bytes, element, sizeof(element) - 1);
        length_bytes += (uint32_t)sizeof(element) - 1;
    }
    const char closer[] = "</usfx>";
    memcpy(document + length_bytes, closer, sizeof(closer) - 1);
    length_bytes += (uint32_t)sizeof(closer) - 1;
    ASSERT(parse_fails(document, length_bytes, USFX_ERR_DEPTH, USFX_ELEMENT_QT));
}

static void test_parse_rejects_attribute_overflow(void)
{
    char document[512];
    uint32_t length_bytes = 0;
    const char opener[] = "<usfx><p";
    memcpy(document, opener, sizeof(opener) - 1);
    length_bytes += (uint32_t)sizeof(opener) - 1;
    for (uint32_t attribute = 1; attribute <= USFX_ATTRS_MAX + 1; attribute += 1) {
        const char *name_bytes = usfx_attribute_name(attribute);
        uint32_t name_length = (uint32_t)strlen(name_bytes);
        document[length_bytes] = ' ';
        length_bytes += 1;
        memcpy(document + length_bytes, name_bytes, name_length);
        length_bytes += name_length;
        const char equals[] = "=\"x\"";
        memcpy(document + length_bytes, equals, sizeof(equals) - 1);
        length_bytes += (uint32_t)sizeof(equals) - 1;
    }
    const char closer[] = "/></usfx>";
    memcpy(document + length_bytes, closer, sizeof(closer) - 1);
    length_bytes += (uint32_t)sizeof(closer) - 1;
    ASSERT(parse_fails(document, length_bytes, USFX_ERR_ATTR_OVERFLOW, USFX_ELEMENT_P));
}

static void test_parse_rejects_duplicate_attribute(void)
{
    ASSERT_FAILS_AT("<usfx><p sfm=\"a\" sfm=\"b\"/></usfx>",
        USFX_ERR_ATTR_DUPLICATE, USFX_ELEMENT_P, 17);
}

static void test_parse_rejects_bad_entities(void)
{
    ASSERT_FAILS_AT("<usfx><p>&bogus;</p></usfx>", USFX_ERR_BAD_ENTITY, USFX_ELEMENT_P, 9);
    ASSERT_FAILS_AT("<usfx><p>&#x110000;</p></usfx>", USFX_ERR_ENTITY_RANGE,
        USFX_ELEMENT_P, 9);
    ASSERT_FAILS_AT("<usfx><p>a & b</p></usfx>", USFX_ERR_BAD_ENTITY, USFX_ELEMENT_P, 11);
    ASSERT_FAILS_AT("<usfx><p>&#;</p></usfx>", USFX_ERR_BAD_ENTITY, USFX_ELEMENT_P, 9);
    // Surrogate halves would encode as ill-formed UTF-8; XML forbids them.
    ASSERT_FAILS_AT("<usfx><p>&#xD800;</p></usfx>", USFX_ERR_ENTITY_RANGE,
        USFX_ELEMENT_P, 9);
    ASSERT_FAILS_AT("<usfx><p>&#55296;</p></usfx>", USFX_ERR_ENTITY_RANGE,
        USFX_ELEMENT_P, 9);
}

static void test_parse_rejects_bad_text(void)
{
    ASSERT_FAILS_AT("<usfx><p>a < b</p></usfx>", USFX_ERR_BAD_TEXT, USFX_ELEMENT_P, 11);
    ASSERT_FAILS_AT("<usfx><p>a ]]> b</p></usfx>", USFX_ERR_BAD_TEXT, USFX_ELEMENT_P, 11);
    ASSERT_FAILS_AT("<usfx><3/></usfx>", USFX_ERR_BAD_TEXT, USFX_ELEMENT_USFX, 6);
    ASSERT_FAILS_AT("<usfx/>junk", USFX_ERR_BAD_TEXT, USFX_ELEMENT_NONE, 7);
}

static void test_parse_rejects_processing_instruction(void)
{
    ASSERT_FAILS_AT("<usfx><?pi?></usfx>", USFX_ERR_BAD_PI, USFX_ELEMENT_USFX, 6);
    ASSERT_FAILS("<usfx><?pi", USFX_ERR_TRUNCATED, USFX_ELEMENT_USFX);
}

static void test_parse_rejects_doctype(void)
{
    ASSERT_FAILS_AT("<!DOCTYPE usfx><usfx/>", USFX_ERR_BAD_DOCTYPE, USFX_ELEMENT_NONE, 0);
    ASSERT_FAILS_AT("<usfx><!ELEMENT p></usfx>", USFX_ERR_BAD_TAG, USFX_ELEMENT_USFX, 6);
}

static void test_parse_rejects_unterminated_structures(void)
{
    ASSERT_FAILS_AT("<usfx><!-- x</usfx>", USFX_ERR_BAD_COMMENT, USFX_ELEMENT_USFX, 6);
    ASSERT_FAILS_AT("<usfx><![CDATA[ x</usfx>", USFX_ERR_BAD_CDATA, USFX_ELEMENT_USFX, 6);
    ASSERT_FAILS_AT("<usfx", USFX_ERR_TRUNCATED, USFX_ELEMENT_USFX, 5);
    ASSERT_FAILS_AT("<usfx><p sfm=\"x></p></usfx>", USFX_ERR_TRUNCATED, USFX_ELEMENT_P, 27);
    ASSERT_FAILS_AT("<usfx><p>text", USFX_ERR_TRUNCATED, USFX_ELEMENT_P, 13);
}

static void test_parse_rejects_close_tag_mismatch(void)
{
    ASSERT_FAILS_AT("<usfx><p></qt></usfx>", USFX_ERR_NESTING, USFX_ELEMENT_P, 11);
    ASSERT_FAILS_AT("</qt>", USFX_ERR_NESTING, USFX_ELEMENT_NONE, 2);
    ASSERT_FAILS_AT("<usfx/><usfx/>", USFX_ERR_NESTING, USFX_ELEMENT_USFX, 8);
}

static void test_parse_rejects_empty_input(void)
{
    recorder record;
    usfx_diag diag = {0};
    ASSERT_EQ((uint32_t)USFX_ERR_INPUT_EMPTY,
        (uint32_t)recorder_parse(&record, "", 0, &diag));
    ASSERT_EQ(1u, diag.line);
    ASSERT_EQ(1u, diag.column);
    ASSERT_EQ(0u, diag.byte_offset);
    ASSERT_EQ((uint32_t)USFX_ELEMENT_NONE, diag.element);
}

static void test_parse_rejects_non_utf8_declaration(void)
{
    ASSERT_FAILS_AT("<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?><usfx/>",
        USFX_ERR_INPUT_NOT_UTF8, USFX_ELEMENT_NONE, 30);
    ASSERT_FAILS("<usfx/><?xml version=\"1.0\"?>", USFX_ERR_BAD_PI, USFX_ELEMENT_NONE);
    ASSERT_FAILS("<?xml version=\"1.0\"", USFX_ERR_TRUNCATED, USFX_ELEMENT_NONE);
}

static void test_parse_rejects_namespace_outside_root(void)
{
    ASSERT_FAILS_AT("<usfx><p xmlns=\"x\"/></usfx>", USFX_ERR_UNKNOWN_ATTRIBUTE,
        USFX_ELEMENT_P, 9);
    ASSERT_FAILS_AT("<usfx><p xsi:type=\"x\"/></usfx>", USFX_ERR_UNKNOWN_ATTRIBUTE,
        USFX_ELEMENT_P, 9);
}

static void test_parse_rejects_bad_tag_forms(void)
{
    ASSERT_FAILS_AT("<usfx><q:qt/></usfx>", USFX_ERR_BAD_TAG, USFX_ELEMENT_NONE, 8);
    ASSERT_FAILS_AT("<usfx></q:qt>", USFX_ERR_BAD_TAG, USFX_ELEMENT_USFX, 9);
    ASSERT_FAILS_AT("<usfx><p sfm/></usfx>", USFX_ERR_BAD_ATTR, USFX_ELEMENT_P, 12);
    ASSERT_FAILS_AT("<usfx><p sfm=x/></usfx>", USFX_ERR_BAD_ATTR, USFX_ELEMENT_P, 13);
}

// Push the entity-decoding scratch to its exact limit and one byte past it.
// The first paragraph is legal (USFX_TEXT_BYTES_MAX decoded bytes); the second
// must fail with TEXT_OVERFLOW rather than truncate or spill.
static void test_parse_rejects_text_overflow(void)
{
    static char document[USFX_TEXT_BYTES_MAX * 10 + 128];
    uint32_t length_bytes = 0;
    const char opener[] = "<usfx><p>";
    memcpy(document + length_bytes, opener, sizeof(opener) - 1);
    length_bytes += (uint32_t)sizeof(opener) - 1;
    const char entity[] = "&amp;";
    for (uint32_t index = 0; index < USFX_TEXT_BYTES_MAX; index += 1) {
        memcpy(document + length_bytes, entity, sizeof(entity) - 1);
        length_bytes += (uint32_t)sizeof(entity) - 1;
    }
    const char middle[] = "</p><p>";
    memcpy(document + length_bytes, middle, sizeof(middle) - 1);
    length_bytes += (uint32_t)sizeof(middle) - 1;
    for (uint32_t index = 0; index <= USFX_TEXT_BYTES_MAX; index += 1) {
        memcpy(document + length_bytes, entity, sizeof(entity) - 1);
        length_bytes += (uint32_t)sizeof(entity) - 1;
    }
    const char closer[] = "</p></usfx>";
    memcpy(document + length_bytes, closer, sizeof(closer) - 1);
    length_bytes += (uint32_t)sizeof(closer) - 1;
    ASSERT(length_bytes <= (uint32_t)sizeof(document));

    recorder record;
    usfx_diag diag = {0};
    usfx_status status = recorder_parse(&record, document, length_bytes, &diag);
    ASSERT_EQ((uint32_t)USFX_ERR_TEXT_OVERFLOW, (uint32_t)status);
    ASSERT_EQ((uint32_t)USFX_ELEMENT_P, diag.element);
    ASSERT(diag.line >= 1);
    ASSERT(diag.column >= 1);
    ASSERT(record.event_count >= 3);
    ASSERT_EQ((uint32_t)USFX_TEXT_BYTES_MAX, record.events[2].text_length_bytes);
}

static void test_parse_rejects_oversized_input(void)
{
    recorder record;
    usfx_diag diag = {0};
    ASSERT_EQ((uint32_t)USFX_ERR_INPUT_TOO_LARGE,
        (uint32_t)recorder_parse(&record, "x", USFX_INPUT_BYTES_MAX + 1, &diag));
    ASSERT_EQ(1u, diag.line);
    ASSERT_EQ(1u, diag.column);
    ASSERT_EQ(0u, diag.byte_offset);
    ASSERT_EQ((uint32_t)USFX_ELEMENT_NONE, diag.element);
}

static void test_parse_short_bom_document(void)
{
    static const char bom_only[] = "\xEF\xBB\xBF";
    ASSERT(parse_fails_at(bom_only, (uint32_t)(sizeof(bom_only) - 1),
        USFX_ERR_TRUNCATED, USFX_ELEMENT_NONE, 3));
    static const char bom_space[] = "\xEF\xBB\xBF ";
    ASSERT(parse_fails_at(bom_space, (uint32_t)(sizeof(bom_space) - 1),
        USFX_ERR_TRUNCATED, USFX_ELEMENT_NONE, 4));
    static const char bom_angle[] = "\xEF\xBB\xBF<";
    ASSERT(parse_fails_at(bom_angle, (uint32_t)(sizeof(bom_angle) - 1),
        USFX_ERR_TRUNCATED, USFX_ELEMENT_NONE, 4));

    recorder record;
    usfx_diag diag = {0};
    static const char bom_root[] = "\xEF\xBB\xBF<usfx/>";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)recorder_parse(&record, bom_root,
        (uint32_t)(sizeof(bom_root) - 1), &diag));
    ASSERT_EQ(2u, record.event_count);
    ASSERT(recorder_start_is(&record, 0, USFX_ELEMENT_USFX));
}

static void test_parse_rejects_cdata_outside_root(void)
{
    ASSERT_FAILS_AT("<![CDATA[x]]><usfx/>", USFX_ERR_BAD_TEXT, USFX_ELEMENT_NONE, 0);
    ASSERT_FAILS_AT("<usfx/><![CDATA[x]]>", USFX_ERR_BAD_TEXT, USFX_ELEMENT_NONE, 7);
}

// Each row is ill-formed for a different reason: a lone continuation, a second
// spelling of an ASCII scalar, a surrogate half, a value past U+10FFFF, or a
// sequence cut short at EOF. The parser must name the first byte of the run.
static const struct {
    const char *bytes;
    uint32_t length_bytes;
    uint32_t invalid_offset_bytes;
} invalid_utf8_cases[] = {
    { "\x80", 1, 0 },
    { "\xBF", 1, 0 },
    { "ab\x80", 3, 2 },
    { "\xC0\xAF", 2, 0 },
    { "\xC1\xBF", 2, 0 },
    { "\xC2", 1, 0 },
    { "\xDF", 1, 0 },
    { "\xE0\x80\xAF", 3, 0 },
    { "\xE0\x9F\xBF", 3, 0 },
    { "\xE0\xA0", 2, 0 },
    { "\xED\xA0\x80", 3, 0 },
    { "\xED\xBF\xBF", 3, 0 },
    { "\xE2\x28\xA1", 3, 0 },
    { "\xF0\x80\x80\xAF", 4, 0 },
    { "\xF0\x8F\xBF\xBF", 4, 0 },
    { "\xF0\x90\x80", 3, 0 },
    { "\xF4\x90\x80\x80", 4, 0 },
    { "\xF5\x80\x80\x80", 4, 0 },
    { "\xFE", 1, 0 },
    { "\xFF", 1, 0 },
};

static void test_parse_rejects_invalid_utf8(void)
{
    for (uint32_t index = 0;
        index < (uint32_t)(sizeof(invalid_utf8_cases) / sizeof(invalid_utf8_cases[0]));
        index += 1) {
        const char *bytes = invalid_utf8_cases[index].bytes;
        uint32_t length_bytes = invalid_utf8_cases[index].length_bytes;
        uint32_t offset_bytes = invalid_utf8_cases[index].invalid_offset_bytes;
        ASSERT(parse_fails_at(bytes, length_bytes, USFX_ERR_INPUT_NOT_UTF8,
            USFX_ELEMENT_NONE, offset_bytes));
    }
}

// The boundary scalars either side of every rejected range must still pass.
static void test_parse_accepts_valid_multibyte_utf8(void)
{
    recorder record;
    usfx_diag diag = {0};
    const char document[] =
        "<usfx><p>\xC2\x80\xDF\xBF\xE0\xA0\x80\xED\x9F\xBF\xEE\x80\x80"
        "\xF0\x90\x80\x80\xF4\x8F\xBF\xBF</p></usfx>";
    static const char expected[] =
        "\xC2\x80\xDF\xBF\xE0\xA0\x80\xED\x9F\xBF\xEE\x80\x80"
        "\xF0\x90\x80\x80\xF4\x8F\xBF\xBF";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)PARSE_LITERAL(&record, document, &diag));
    ASSERT_EQ(5u, record.event_count);
    ASSERT(recorder_text_is(&record, 2, expected, (uint32_t)(sizeof(expected) - 1)));
    ASSERT(record.position_order_ok);
}

// ---------------------------------------------------------------------------
// usfx_entity_decode, the public raw-span decoder.
// ---------------------------------------------------------------------------

static void test_entity_decode_api(void)
{
    char target[64];
    uint32_t decoded_length = 0;
    const char source[] = "a&amp;b&lt;c&gt;d&quot;e&apos;f&#65;&#x42;&#x1F600;";
    static const char expected[] = "a&b<c>d\"e'fAB\xF0\x9F\x98\x80";
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)usfx_entity_decode(target,
        (uint32_t)sizeof(target), source, (uint32_t)sizeof(source) - 1, &decoded_length));
    ASSERT_EQ((uint32_t)sizeof(expected) - 1, decoded_length);
    ASSERT(memcmp(target, expected, decoded_length) == 0);

    decoded_length = 0;
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)usfx_entity_decode(target,
        (uint32_t)sizeof(target), "", 0, &decoded_length));
    ASSERT_EQ(0u, decoded_length);

    // Seven hexadecimal digits are legal (leading zeros), and decimal
    // references tolerate leading zeros as well.
    const char padded[] = "&#x010FFFF;&#00065;";
    static const char padded_expected[] = "\xF4\x8F\xBF\xBF" "A";
    decoded_length = 0;
    ASSERT_EQ((uint32_t)USFX_OK, (uint32_t)usfx_entity_decode(target,
        (uint32_t)sizeof(target), padded, (uint32_t)sizeof(padded) - 1,
        &decoded_length));
    ASSERT_EQ((uint32_t)sizeof(padded_expected) - 1, decoded_length);
    ASSERT(memcmp(target, padded_expected, decoded_length) == 0);
}

static void test_entity_decode_errors(void)
{
    char target[32];
    uint32_t decoded_length = 777;
    const char *bad = "&bogus;";
    ASSERT_EQ((uint32_t)USFX_ERR_BAD_ENTITY, (uint32_t)usfx_entity_decode(target,
        (uint32_t)sizeof(target), bad, (uint32_t)strlen(bad), &decoded_length));
    ASSERT_EQ(777u, decoded_length);
    const char *range = "&#x110000;";
    ASSERT_EQ((uint32_t)USFX_ERR_ENTITY_RANGE, (uint32_t)usfx_entity_decode(target,
        (uint32_t)sizeof(target), range, (uint32_t)strlen(range), &decoded_length));
    ASSERT_EQ(777u, decoded_length);
    const char *bare = "a & b";
    ASSERT_EQ((uint32_t)USFX_ERR_BAD_ENTITY, (uint32_t)usfx_entity_decode(target,
        (uint32_t)sizeof(target), bare, (uint32_t)strlen(bare), &decoded_length));
    ASSERT_EQ(777u, decoded_length);
    // Surrogates are valid numbers inside the range bound but invalid Unicode
    // scalars, and must be rejected like any other out-of-range value.
    const char *surrogate = "&#xDFFF;";
    ASSERT_EQ((uint32_t)USFX_ERR_ENTITY_RANGE, (uint32_t)usfx_entity_decode(target,
        (uint32_t)sizeof(target), surrogate, (uint32_t)strlen(surrogate),
        &decoded_length));
    ASSERT_EQ(777u, decoded_length);
}

// Test registry: one entry per test. Append new tests here; the runner
// counts and calls them in order, and stops early only on an ASSERT return
// within the failing test itself.
typedef void (*test_function)(void);

static const test_function tests[] = {
    test_status_strings_are_defined,
    test_vocabulary_lookup_round_trip,
    test_parse_empty_root,
    test_parse_real_fixture_prefix,
    test_parse_verses_and_empty_elements,
    test_parse_footnote_and_cross_reference,
    test_parse_tables_and_milestones,
    test_parse_attribute_quote_styles_and_empty_values,
    test_parse_comments,
    test_parse_cdata,
    test_parse_entity_decoding_in_text,
    test_parse_attribute_values_stay_raw,
    test_parse_multiline_text,
    test_parse_namespace_attributes_on_root,
    test_parse_character_style_nesting,
    test_parse_comment_handler_is_optional,
    test_parse_reports_event_positions,
    test_parse_self_closed_positions,
    test_parse_event_order,
    test_parse_rejects_unknown_element,
    test_parse_rejects_unknown_attribute,
    test_parse_rejects_depth_overflow,
    test_parse_rejects_attribute_overflow,
    test_parse_rejects_duplicate_attribute,
    test_parse_rejects_bad_entities,
    test_parse_rejects_bad_text,
    test_parse_rejects_processing_instruction,
    test_parse_rejects_doctype,
    test_parse_rejects_unterminated_structures,
    test_parse_rejects_close_tag_mismatch,
    test_parse_rejects_empty_input,
    test_parse_rejects_non_utf8_declaration,
    test_parse_rejects_namespace_outside_root,
    test_parse_rejects_bad_tag_forms,
    test_parse_rejects_text_overflow,
    test_parse_rejects_oversized_input,
    test_parse_short_bom_document,
    test_parse_rejects_cdata_outside_root,
    test_parse_rejects_invalid_utf8,
    test_parse_accepts_valid_multibyte_utf8,
    test_entity_decode_api,
    test_entity_decode_errors,
};

static void run_all_tests(void)
{
    test_count = (uint32_t)(sizeof(tests) / sizeof(tests[0]));
    for (uint32_t index = 0; index < test_count; index += 1) {
        tests[index]();
    }
}
