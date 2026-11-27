// render_html.c — render one compiled chapter as an HTML fragment.
//
// The walk is intentionally small and local: HTML needs a tag stack and an
// "ignore this subtree" depth, which USFM does not share. The shared mechanics
// (pool reads, attribute decoding, escaping, overflow) live in render_common.c;
// only the element mapping and nesting differ, so duplicating the loop here and
// in render_usfm.c is clearer than a callback layer that would re-dispatch to
// the same per-element functions.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include "internal.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

typedef enum html_close_kind {
    HTML_CLOSE_NONE = 0,
    HTML_CLOSE_DIV,
    HTML_CLOSE_SPAN,
    HTML_CLOSE_TABLE,
    HTML_CLOSE_ROW,
    HTML_CLOSE_HEADER_CELL,
    HTML_CLOSE_DATA_CELL,
    HTML_CLOSE_FIGURE,
    HTML_CLOSE_FIGCAPTION,
    HTML_CLOSE_ASIDE,
    HTML_CLOSE_SECTION,
    HTML_CLOSE_ANCHOR,
} html_close_kind;

typedef struct html_renderer {
    usfx_render_state common;
    uint32_t element_stack[USFX_DEPTH_MAX];
    uint32_t open_depth;
    uint8_t close_stack[USFX_DEPTH_MAX];
    uint32_t close_depth;
    uint32_t ignore_depth;
    uint32_t figure_depth;
    uint32_t book_index;
    uint32_t chapter_index;
    uint32_t chapter_number;
    uint32_t current_verse_number;
    bool in_verse;
    uint32_t note_depth;
    uint32_t d_depth;
    const char *book_code_bytes;
    uint32_t book_code_length_bytes;
} html_renderer;

#define HTML_PUT(renderer, literal) \
    usfx_render_put_bytes(&(renderer)->common, (literal), (uint32_t)(sizeof(literal) - 1))

static bool html_is_suppressed(uint32_t element)
{
    switch (element) {
    case USFX_ELEMENT_USFX:
    case USFX_ELEMENT_BOOK:
    case USFX_ELEMENT_ID:
    case USFX_ELEMENT_H:
    case USFX_ELEMENT_LANGUAGECODE:
    case USFX_ELEMENT_TOC:
    case USFX_ELEMENT_TOCA:
    case USFX_ELEMENT_REM:
    case USFX_ELEMENT_IDE:
    case USFX_ELEMENT_USFM:
    case USFX_ELEMENT_NDX:
    case USFX_ELEMENT_SECTIONBOUNDARY:
    case USFX_ELEMENT_GENERATED:
        return true;
    default:
        return false;
    }
}

static bool html_is_figure_child(uint32_t element)
{
    switch (element) {
    case USFX_ELEMENT_CATALOG:
    case USFX_ELEMENT_DESCRIPTION:
    case USFX_ELEMENT_SIZE:
    case USFX_ELEMENT_LOCATION:
    case USFX_ELEMENT_COPYRIGHT:
    case USFX_ELEMENT_CAPTION:
    case USFX_ELEMENT_REFERENCE:
        return true;
    default:
        return false;
    }
}

static bool html_is_paragraph(uint32_t element)
{
    switch (element) {
    case USFX_ELEMENT_D:
    case USFX_ELEMENT_FP:
    case USFX_ELEMENT_MS:
    case USFX_ELEMENT_MT:
    case USFX_ELEMENT_P:
    case USFX_ELEMENT_PARA:
    case USFX_ELEMENT_Q:
    case USFX_ELEMENT_QD:
    case USFX_ELEMENT_RQ:
    case USFX_ELEMENT_S:
        return true;
    default:
        return false;
    }
}

static bool html_is_note(uint32_t element)
{
    switch (element) {
    case USFX_ELEMENT_F:
    case USFX_ELEMENT_EF:
    case USFX_ELEMENT_X:
    case USFX_ELEMENT_EX:
        return true;
    default:
        return false;
    }
}

// Words inside notes must not claim the surrounding verse: the popup's
// cross-pane match walks verse siblings, and note text is not a sibling.
static void html_track_verse_context(html_renderer *renderer, uint32_t element)
{
    assert(renderer != NULL);
    if (html_is_note(element)) {
        assert(renderer->note_depth < USFX_DEPTH_MAX);
        renderer->note_depth += 1;
    } else if (element == USFX_ELEMENT_D) {
        assert(renderer->d_depth < USFX_DEPTH_MAX);
        renderer->d_depth += 1;
    }
}

static void html_untrack_verse_context(html_renderer *renderer, uint32_t element)
{
    assert(renderer != NULL);
    if (html_is_note(element)) {
        assert(renderer->note_depth > 0);
        renderer->note_depth -= 1;
    } else if (element == USFX_ELEMENT_D) {
        assert(renderer->d_depth > 0);
        renderer->d_depth -= 1;
    }
}

static uint32_t html_decimal_digits(uint32_t value, char digits[10])
{
    assert(digits != NULL);
    uint32_t count = 0;
    do {
        digits[count] = (char)('0' + (value % 10));
        count += 1;
        value /= 10;
    } while (value > 0 && count < 10);
    for (uint32_t index = 0; index < count / 2; index += 1) {
        char swap = digits[index];
        digits[index] = digits[count - 1 - index];
        digits[count - 1 - index] = swap;
    }
    return count;
}

static bool html_parse_u32(const char *bytes, uint32_t length_bytes, uint32_t *value_out)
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

// The verse id is "N" or "N-M"; the visible span already shows id, and
// data-verse-number exposes just the start N for search-hit scrolling without
// reconstructing a raw id like "15-16" in JS.
static uint32_t html_verse_start_number(const char *bytes, uint32_t length_bytes)
{
    assert(bytes != NULL || length_bytes == 0);
    uint32_t value = 0;
    for (uint32_t index = 0; index < length_bytes; index += 1) {
        unsigned char byte = (unsigned char)bytes[index];
        if (byte < '0' || byte > '9') {
            break;
        }
        value = value * 10 + (uint32_t)(byte - '0');
    }
    assert(value <= UINT32_MAX);
    return value;
}

// Write the sfm/style/name marker, sanitised, then append the level suffix
// when it is not already part of the marker.
static void html_emit_class_value(html_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    usfx_render_state *state = &renderer->common;
    const char *value = NULL;
    uint32_t value_length_bytes = 0;
    const char *marker = NULL;
    uint32_t marker_length_bytes = 0;
    bool found = usfx_render_attribute_find(state->doc, blob_offset_bytes,
        USFX_ATTRIBUTE_SFM, &value, &value_length_bytes);
    if (!found) {
        found = usfx_render_attribute_find(state->doc, blob_offset_bytes,
            USFX_ATTRIBUTE_STYLE, &value, &value_length_bytes);
    }
    if (found) {
        if (!usfx_render_decode_attribute(state, value, value_length_bytes, element,
                &marker, &marker_length_bytes)) {
            return;
        }
    } else {
        marker = usfx_element_name(element);
        marker_length_bytes = (uint32_t)strlen(marker);
    }
    uint32_t class_start_bytes = state->out_length_bytes;
    usfx_render_put_html_class(state, marker, marker_length_bytes);
    uint32_t class_end_bytes = state->out_length_bytes;

    found = usfx_render_attribute_find(state->doc, blob_offset_bytes, USFX_ATTRIBUTE_LEVEL,
        &value, &value_length_bytes);
    if (!found) {
        return;
    }
    if (!usfx_render_decode_attribute(state, value, value_length_bytes, element, &marker,
            &marker_length_bytes)) {
        return;
    }
    uint32_t level = 0;
    if (!html_parse_u32(marker, marker_length_bytes, &level)) {
        return;
    }
    if (level == 1) {
        return;
    }
    char digits[10];
    uint32_t digit_count = html_decimal_digits(level, digits);
    if (class_end_bytes - class_start_bytes >= digit_count) {
        const char *tail = state->out_bytes + class_end_bytes - digit_count;
        if (memcmp(tail, digits, digit_count) == 0) {
            return;
        }
    }
    usfx_render_put_bytes(state, digits, digit_count);
}

static void html_emit_open(html_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes, bool paragraph)
{
    assert(renderer != NULL);
    assert(element > USFX_ELEMENT_NONE);
    if (paragraph) {
        HTML_PUT(renderer, "<div class=\"");
    } else {
        HTML_PUT(renderer, "<span class=\"");
    }
    html_emit_class_value(renderer, element, blob_offset_bytes);
    HTML_PUT(renderer, "\">");
}

static void html_emit_data_attribute(html_renderer *renderer, uint32_t blob_offset_bytes,
    uint32_t attribute, const char *name, uint32_t element)
{
    assert(renderer != NULL);
    assert(name != NULL);
    const char *value = NULL;
    uint32_t value_length_bytes = 0;
    if (!usfx_render_attribute_find(renderer->common.doc, blob_offset_bytes, attribute,
            &value, &value_length_bytes)) {
        return;
    }
    const char *decoded = NULL;
    uint32_t decoded_length_bytes = 0;
    if (!usfx_render_decode_attribute(&renderer->common, value, value_length_bytes, element,
            &decoded, &decoded_length_bytes)) {
        return;
    }
    HTML_PUT(renderer, " data-");
    usfx_render_put_bytes(&renderer->common, name, (uint32_t)strlen(name));
    HTML_PUT(renderer, "=\"");
    usfx_render_put_html_attribute(&renderer->common, decoded, decoded_length_bytes);
    HTML_PUT(renderer, "\"");
}

static void html_emit_all_data_attributes(html_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    uint32_t count = usfx_render_attribute_count(renderer->common.doc, blob_offset_bytes);
    for (uint32_t index = 0; index < count; index += 1) {
        uint32_t name = 0;
        const char *value = NULL;
        uint32_t value_length_bytes = 0;
        if (!usfx_render_attribute_at(renderer->common.doc, blob_offset_bytes, index,
                &name, &value, &value_length_bytes)) {
            return;
        }
        const char *name_bytes = usfx_attribute_name(name);
        assert(name_bytes != NULL);
        assert(strcmp(name_bytes, "?") != 0);
        const char *decoded = NULL;
        uint32_t decoded_length_bytes = 0;
        if (!usfx_render_decode_attribute(&renderer->common, value, value_length_bytes,
                element, &decoded, &decoded_length_bytes)) {
            return;
        }
        HTML_PUT(renderer, " data-");
        usfx_render_put_bytes(&renderer->common, name_bytes,
            (uint32_t)strlen(name_bytes));
        HTML_PUT(renderer, "=\"");
        usfx_render_put_html_attribute(&renderer->common, decoded, decoded_length_bytes);
        HTML_PUT(renderer, "\"");
    }
}

// A word's verse is a sibling-level property in USFX, so the renderer carries
// the open v number down to each w. Psalm titles (d) have no verse id and use
// 0; words in notes or outside both contexts carry no data-v at all.
static void html_emit_word_verse_data(html_renderer *renderer)
{
    assert(renderer != NULL);
    if (renderer->note_depth > 0) {
        return;
    }
    if (renderer->in_verse) {
        HTML_PUT(renderer, " data-v=\"");
        usfx_render_put_decimal(&renderer->common,
            renderer->current_verse_number);
        HTML_PUT(renderer, "\"");
        return;
    }
    if (renderer->d_depth > 0) {
        HTML_PUT(renderer, " data-v=\"0\"");
    }
}

static void html_push_element(html_renderer *renderer, uint32_t element)
{
    assert(renderer != NULL);
    assert(renderer->open_depth < USFX_DEPTH_MAX);
    renderer->element_stack[renderer->open_depth] = element;
    renderer->open_depth += 1;
    renderer->common.current_element = element;
}

static void html_push_close(html_renderer *renderer, uint8_t kind)
{
    assert(renderer != NULL);
    assert(kind != HTML_CLOSE_NONE);
    assert(renderer->close_depth < USFX_DEPTH_MAX);
    renderer->close_stack[renderer->close_depth] = kind;
    renderer->close_depth += 1;
}

static void html_emit_key(html_renderer *renderer, bool attribute)
{
    assert(renderer != NULL);
    if (attribute) {
        usfx_render_put_html_attribute(&renderer->common,
            renderer->book_code_bytes, renderer->book_code_length_bytes);
    } else {
        usfx_render_put_bytes(&renderer->common, renderer->book_code_bytes,
            renderer->book_code_length_bytes);
    }
}

static void html_emit_verse(html_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    usfx_render_state *state = &renderer->common;
    const char *id_value = NULL;
    uint32_t id_length_bytes = 0;
    const char *value = NULL;
    uint32_t value_length_bytes = 0;
    bool has_id = usfx_render_attribute_find(state->doc, blob_offset_bytes,
        USFX_ATTRIBUTE_ID, &value, &value_length_bytes);
    if (has_id) {
        if (!usfx_render_decode_attribute(state, value, value_length_bytes, element,
                &id_value, &id_length_bytes)) {
            return;
        }
    }
    uint32_t verse_number = 0;
    if (has_id) {
        verse_number = html_verse_start_number(id_value, id_length_bytes);
    }
    // Every following w belongs to this verse until ve closes it, including
    // words inside nested character styles; the marker span itself is ignored.
    renderer->current_verse_number = verse_number;
    renderer->in_verse = true;
    HTML_PUT(renderer, "<span class=\"verse\" id=\"V-");
    html_emit_key(renderer, true);
    HTML_PUT(renderer, "-");
    usfx_render_put_decimal(state, renderer->chapter_number);
    HTML_PUT(renderer, "-");
    if (has_id) {
        usfx_render_put_html_attribute(state, id_value, id_length_bytes);
    }
    HTML_PUT(renderer, "\"");
    html_emit_data_attribute(renderer, blob_offset_bytes, USFX_ATTRIBUTE_BCV, "bcv", element);
    html_emit_data_attribute(renderer, blob_offset_bytes, USFX_ATTRIBUTE_VP, "vp", element);
    HTML_PUT(renderer, " data-verse-number=\"");
    usfx_render_put_decimal(state, verse_number);
    HTML_PUT(renderer, "\">");
    if (has_id) {
        // Data-attribute decoding reused the shared scratch, so decode the id
        // again before writing the visible number.
        if (!usfx_render_decode_attribute(state, value, value_length_bytes, element,
                &id_value, &id_length_bytes)) {
            return;
        }
        usfx_render_put_html_text(state, id_value, id_length_bytes);
    }
    HTML_PUT(renderer, "</span>");
}

static void html_emit_note(html_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    usfx_render_state *state = &renderer->common;
    const char *name = usfx_element_name(element);
    assert(name != NULL);
    HTML_PUT(renderer, "<span class=\"note ");
    usfx_render_put_bytes(state, name, (uint32_t)strlen(name));
    HTML_PUT(renderer, "\" role=\"doc-footnote\"");
    html_emit_data_attribute(renderer, blob_offset_bytes, USFX_ATTRIBUTE_CALLER, "caller",
        element);
    HTML_PUT(renderer, ">");

    const char *caller = NULL;
    uint32_t caller_length_bytes = 0;
    if (usfx_render_attribute_find(state->doc, blob_offset_bytes, USFX_ATTRIBUTE_CALLER,
            &caller, &caller_length_bytes)) {
        const char *decoded = NULL;
        uint32_t decoded_length_bytes = 0;
        if (!usfx_render_decode_attribute(state, caller, caller_length_bytes, element,
                &decoded, &decoded_length_bytes)) {
            return;
        }
        if (!(decoded_length_bytes == 1 && decoded[0] == '-')) {
            HTML_PUT(renderer, "<sup class=\"notemark\">");
            if (decoded_length_bytes == 1 && decoded[0] == '+') {
                HTML_PUT(renderer, "*");
            } else {
                usfx_render_put_html_text(state, decoded, decoded_length_bytes);
            }
            HTML_PUT(renderer, "</sup>");
        }
    }
    html_push_close(renderer, HTML_CLOSE_SPAN);
}

static void html_emit_milestone(html_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    HTML_PUT(renderer, "<span class=\"milestone\"");
    html_emit_data_attribute(renderer, blob_offset_bytes, USFX_ATTRIBUTE_SFM, "sfm", element);
    html_emit_data_attribute(renderer, blob_offset_bytes, USFX_ATTRIBUTE_LEVEL, "level",
        element);
    html_emit_data_attribute(renderer, blob_offset_bytes, USFX_ATTRIBUTE_ATTRIBUTE,
        "attribute", element);
    HTML_PUT(renderer, ">");
    html_push_close(renderer, HTML_CLOSE_SPAN);
}

static bool html_start_verse_or_break(html_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    assert(element > USFX_ELEMENT_NONE);
    switch (element) {
    case USFX_ELEMENT_V:
        html_emit_verse(renderer, element, blob_offset_bytes);
        renderer->ignore_depth = 1;
        return true;
    case USFX_ELEMENT_C:
    case USFX_ELEMENT_CP:
        renderer->ignore_depth = 1;
        return true;
    case USFX_ELEMENT_VE:
        renderer->in_verse = false;
        renderer->ignore_depth = 1;
        return true;
    case USFX_ELEMENT_B:
        HTML_PUT(renderer, "<div class=\"b\">&#160;</div>");
        renderer->ignore_depth = 1;
        return true;
    case USFX_ELEMENT_OPTIONALLINEBREAK:
        HTML_PUT(renderer, "<wbr>");
        renderer->ignore_depth = 1;
        return true;
    default:
        return false;
    }
}

static bool html_start_table(html_renderer *renderer, uint32_t element)
{
    assert(renderer != NULL);
    assert(element > USFX_ELEMENT_NONE);
    switch (element) {
    case USFX_ELEMENT_TABLE:
        HTML_PUT(renderer, "<table class=\"table\"><tbody>");
        html_push_close(renderer, HTML_CLOSE_TABLE);
        return true;
    case USFX_ELEMENT_TR:
        HTML_PUT(renderer, "<tr>");
        html_push_close(renderer, HTML_CLOSE_ROW);
        return true;
    case USFX_ELEMENT_TH:
        HTML_PUT(renderer, "<th class=\"th\">");
        html_push_close(renderer, HTML_CLOSE_HEADER_CELL);
        return true;
    case USFX_ELEMENT_THR:
        HTML_PUT(renderer, "<th class=\"thr\">");
        html_push_close(renderer, HTML_CLOSE_HEADER_CELL);
        return true;
    case USFX_ELEMENT_TC:
        HTML_PUT(renderer, "<td class=\"tc\">");
        html_push_close(renderer, HTML_CLOSE_DATA_CELL);
        return true;
    case USFX_ELEMENT_TCR:
        HTML_PUT(renderer, "<td class=\"tcr\">");
        html_push_close(renderer, HTML_CLOSE_DATA_CELL);
        return true;
    default:
        return false;
    }
}

static bool html_start_note_or_link(html_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    assert(element > USFX_ELEMENT_NONE);
    usfx_render_state *state = &renderer->common;
    switch (element) {
    case USFX_ELEMENT_F:
    case USFX_ELEMENT_EF:
    case USFX_ELEMENT_X:
    case USFX_ELEMENT_EX:
        html_emit_note(renderer, element, blob_offset_bytes);
        return true;
    case USFX_ELEMENT_W:
        HTML_PUT(renderer, "<span class=\"");
        html_emit_class_value(renderer, element, blob_offset_bytes);
        HTML_PUT(renderer, "\"");
        html_emit_word_verse_data(renderer);
        html_emit_all_data_attributes(renderer, element, blob_offset_bytes);
        HTML_PUT(renderer, ">");
        html_push_close(renderer, HTML_CLOSE_SPAN);
        return true;
    case USFX_ELEMENT_REF: {
        const char *target = NULL;
        uint32_t target_length_bytes = 0;
        bool has_target = usfx_render_attribute_find(state->doc, blob_offset_bytes,
            USFX_ATTRIBUTE_TGT, &target, &target_length_bytes);
        if (has_target) {
            const char *decoded = NULL;
            uint32_t decoded_length_bytes = 0;
            if (!usfx_render_decode_attribute(state, target, target_length_bytes, element,
                    &decoded, &decoded_length_bytes)) {
                return true;
            }
            HTML_PUT(renderer, "<a class=\"ref\" href=\"#");
            usfx_render_put_html_attribute(state, decoded, decoded_length_bytes);
            HTML_PUT(renderer, "\">");
            html_push_close(renderer, HTML_CLOSE_ANCHOR);
        } else {
            HTML_PUT(renderer, "<span class=\"ref\">");
            html_push_close(renderer, HTML_CLOSE_SPAN);
        }
        return true;
    }
    case USFX_ELEMENT_JMP:
        HTML_PUT(renderer, "<span class=\"jmp\"");
        html_emit_data_attribute(renderer, blob_offset_bytes, USFX_ATTRIBUTE_LINK_ID,
            "link-id", element);
        HTML_PUT(renderer, ">");
        html_push_close(renderer, HTML_CLOSE_SPAN);
        return true;
    default:
        return false;
    }
}

static bool html_start_container(html_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    assert(element > USFX_ELEMENT_NONE);
    switch (element) {
    case USFX_ELEMENT_FIG:
        HTML_PUT(renderer, "<figure class=\"fig\">");
        renderer->figure_depth += 1;
        html_push_close(renderer, HTML_CLOSE_FIGURE);
        return true;
    case USFX_ELEMENT_SIDEBAR:
        HTML_PUT(renderer, "<aside class=\"sidebar\">");
        html_push_close(renderer, HTML_CLOSE_ASIDE);
        return true;
    case USFX_ELEMENT_PERIPH:
        HTML_PUT(renderer, "<section class=\"periph\">");
        html_push_close(renderer, HTML_CLOSE_SECTION);
        return true;
    case USFX_ELEMENT_MILESTONE:
        html_emit_milestone(renderer, element, blob_offset_bytes);
        return true;
    default:
        return false;
    }
}

static bool html_start_figure_child(html_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    if (!html_is_figure_child(element)) {
        return false;
    }
    if (renderer->figure_depth == 0) {
        renderer->ignore_depth = 1;
        return true;
    }
    if (element == USFX_ELEMENT_CAPTION) {
        HTML_PUT(renderer, "<figcaption class=\"caption\">");
        html_push_close(renderer, HTML_CLOSE_FIGCAPTION);
        return true;
    }
    html_emit_open(renderer, element, blob_offset_bytes, false);
    html_push_close(renderer, HTML_CLOSE_SPAN);
    return true;
}

static void html_start(html_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    assert(element > USFX_ELEMENT_NONE);
    assert(element < USFX_ELEMENT_COUNT);
    html_push_element(renderer, element);
    if (renderer->ignore_depth > 0) {
        renderer->ignore_depth += 1;
        return;
    }
    if (html_is_suppressed(element)) {
        renderer->ignore_depth = 1;
        return;
    }
    html_track_verse_context(renderer, element);
    if (html_start_figure_child(renderer, element, blob_offset_bytes)) {
        return;
    }
    if (html_start_verse_or_break(renderer, element, blob_offset_bytes)) {
        return;
    }
    if (html_start_table(renderer, element)) {
        return;
    }
    if (html_start_note_or_link(renderer, element, blob_offset_bytes)) {
        return;
    }
    if (html_start_container(renderer, element, blob_offset_bytes)) {
        return;
    }
    if (html_is_paragraph(element)) {
        html_emit_open(renderer, element, blob_offset_bytes, true);
        html_push_close(renderer, HTML_CLOSE_DIV);
    } else {
        html_emit_open(renderer, element, blob_offset_bytes, false);
        html_push_close(renderer, HTML_CLOSE_SPAN);
    }
}

static void html_emit_close_kind(html_renderer *renderer, uint8_t kind)
{
    assert(renderer != NULL);
    switch (kind) {
    case HTML_CLOSE_DIV:
        HTML_PUT(renderer, "</div>");
        return;
    case HTML_CLOSE_SPAN:
        HTML_PUT(renderer, "</span>");
        return;
    case HTML_CLOSE_TABLE:
        HTML_PUT(renderer, "</tbody></table>");
        return;
    case HTML_CLOSE_ROW:
        HTML_PUT(renderer, "</tr>");
        return;
    case HTML_CLOSE_HEADER_CELL:
        HTML_PUT(renderer, "</th>");
        return;
    case HTML_CLOSE_DATA_CELL:
        HTML_PUT(renderer, "</td>");
        return;
    case HTML_CLOSE_FIGURE:
        HTML_PUT(renderer, "</figure>");
        return;
    case HTML_CLOSE_FIGCAPTION:
        HTML_PUT(renderer, "</figcaption>");
        return;
    case HTML_CLOSE_ASIDE:
        HTML_PUT(renderer, "</aside>");
        return;
    case HTML_CLOSE_SECTION:
        HTML_PUT(renderer, "</section>");
        return;
    case HTML_CLOSE_ANCHOR:
        HTML_PUT(renderer, "</a>");
        return;
    default:
        assert(false);
        return;
    }
}

static void html_end(html_renderer *renderer, uint32_t element)
{
    assert(renderer != NULL);
    assert(renderer->open_depth > 0);
    renderer->open_depth -= 1;
    assert(renderer->element_stack[renderer->open_depth] == element);
    renderer->common.current_element = renderer->open_depth > 0
        ? renderer->element_stack[renderer->open_depth - 1]
        : USFX_ELEMENT_NONE;
    if (renderer->ignore_depth > 0) {
        renderer->ignore_depth -= 1;
        return;
    }
    assert(renderer->close_depth > 0);
    renderer->close_depth -= 1;
    html_emit_close_kind(renderer, renderer->close_stack[renderer->close_depth]);
    html_untrack_verse_context(renderer, element);
    if (element == USFX_ELEMENT_FIG) {
        assert(renderer->figure_depth > 0);
        renderer->figure_depth -= 1;
    }
}

static void html_text(html_renderer *renderer, const char *bytes, uint32_t length_bytes)
{
    assert(renderer != NULL);
    assert(bytes != NULL || length_bytes == 0);
    if (renderer->ignore_depth > 0 || length_bytes == 0) {
        return;
    }
    usfx_render_put_html_text(&renderer->common, bytes, length_bytes);
}

static usfx_status html_walk(html_renderer *renderer, uint32_t first_record,
    uint32_t end_record)
{
    assert(renderer != NULL);
    assert(first_record <= end_record);
    assert(end_record <= renderer->common.doc->record_count);
    for (uint32_t index = first_record; index < end_record; index += 1) {
        if (renderer->common.status != USFX_OK) {
            break;
        }
        renderer->common.record_index = index;
        const usfx_record *record = &renderer->common.doc->records[index];
        if (record->op == USFX_RECORD_TEXT) {
            const char *bytes = NULL;
            uint32_t length_bytes = 0;
            usfx_render_text_span(renderer->common.doc, record->payload, &bytes,
                &length_bytes);
            html_text(renderer, bytes, length_bytes);
        } else if (record->op == USFX_RECORD_ELEMENT_END) {
            html_end(renderer, record->payload);
        } else {
            assert(record->op >= USFX_RECORD_ELEMENT_START_MIN);
            assert(record->op <= USFX_RECORD_ELEMENT_START_MAX);
            html_start(renderer, record->op, record->payload);
        }
    }
    return renderer->common.status;
}

static void html_emit_wrapper(html_renderer *renderer)
{
    assert(renderer != NULL);
    usfx_render_state *state = &renderer->common;
    HTML_PUT(renderer, "<section class=\"chapter\" id=\"C-");
    html_emit_key(renderer, false);
    HTML_PUT(renderer, "-");
    usfx_render_put_decimal(state, renderer->chapter_number);
    HTML_PUT(renderer, "\" data-book=\"");
    html_emit_key(renderer, true);
    HTML_PUT(renderer, "\" data-chapter=\"");
    usfx_render_put_decimal(state, renderer->chapter_number);
    HTML_PUT(renderer, "\">\n");
    if (renderer->chapter_number > 0) {
        HTML_PUT(renderer, "<div class=\"chapter-label\" id=\"V-");
        html_emit_key(renderer, false);
        HTML_PUT(renderer, "-");
        usfx_render_put_decimal(state, renderer->chapter_number);
        HTML_PUT(renderer, "-0\">");
        usfx_render_put_decimal(state, renderer->chapter_number);
        HTML_PUT(renderer, "</div>\n");
    }
}

usfx_status usfx_render_html(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index, char *out_buffer, uint32_t out_capacity_bytes,
    uint32_t *html_length_bytes_out, usfx_diag *diag_out)
{
    assert(doc != NULL);
    assert(html_length_bytes_out != NULL);
    assert(book_index < doc->book_count);
    assert(chapter_index < doc->books[book_index].chapter_count);

    html_renderer renderer = {0};
    usfx_render_state_init(&renderer.common, doc, out_buffer, out_capacity_bytes,
        USFX_ERR_HTML_OVERFLOW, diag_out);
    renderer.book_index = book_index;
    renderer.chapter_index = chapter_index;
    uint32_t chapter_offset = doc->books[book_index].chapter_first + chapter_index;
    const usfx_chapter_entry *chapter = &doc->chapters[chapter_offset];
    renderer.chapter_number = chapter->number;
    renderer.book_code_bytes = doc->pool + doc->books[book_index].code_offset_bytes;
    renderer.book_code_length_bytes = doc->books[book_index].code_length_bytes;

    html_emit_wrapper(&renderer);
    if (renderer.common.status == USFX_OK) {
        (void)html_walk(&renderer, chapter->record_offset, chapter->record_end);
    }
    if (renderer.common.status == USFX_OK) {
        HTML_PUT(&renderer, "</section>");
    }
    return usfx_render_finish(&renderer.common, html_length_bytes_out);
}
