// render_usfm.c — render one compiled book as USFM 3.0 text.
//
// The walk mirrors render_html.c's loop but not its tag stack: USFM is
// line-oriented and closes character markers by name, so the end handler
// re-reads the same marker attributes instead of storing a tag kind. Shared
// pool/attribute/escaping logic lives in render_common.c.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include "internal.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

typedef struct usfm_renderer {
    usfx_render_state common;
    uint32_t element_stack[USFX_DEPTH_MAX];
    uint32_t blob_stack[USFX_DEPTH_MAX];
    uint32_t open_depth;
    uint32_t ignore_depth;
    uint32_t figure_depth;
    uint32_t figure_field_element;
    bool figure_field_quoted;
} usfm_renderer;

#define USFM_PUT(renderer, literal) \
    usfx_render_put_bytes(&(renderer)->common, (literal), (uint32_t)(sizeof(literal) - 1))

static bool usfm_is_paragraph(uint32_t element)
{
    switch (element) {
    case USFX_ELEMENT_D:
    case USFX_ELEMENT_FP:
    case USFX_ELEMENT_CL:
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

static bool usfm_is_note_field(uint32_t element)
{
    switch (element) {
    case USFX_ELEMENT_FR:
    case USFX_ELEMENT_FK:
    case USFX_ELEMENT_FQ:
    case USFX_ELEMENT_FQA:
    case USFX_ELEMENT_FT:
    case USFX_ELEMENT_FL:
    case USFX_ELEMENT_FV:
    case USFX_ELEMENT_FW:
    case USFX_ELEMENT_FP:
    case USFX_ELEMENT_XO:
    case USFX_ELEMENT_XT:
    case USFX_ELEMENT_XK:
    case USFX_ELEMENT_XQ:
    case USFX_ELEMENT_XOT:
    case USFX_ELEMENT_XNT:
    case USFX_ELEMENT_XTA:
    case USFX_ELEMENT_XDC:
    case USFX_ELEMENT_FDC:
        return true;
    default:
        return false;
    }
}

static bool usfm_is_suppressed(uint32_t element)
{
    switch (element) {
    case USFX_ELEMENT_USFX:
    case USFX_ELEMENT_LANGUAGECODE:
    case USFX_ELEMENT_GENERATED:
    case USFX_ELEMENT_SECTIONBOUNDARY:
    case USFX_ELEMENT_OPTIONALLINEBREAK:
    case USFX_ELEMENT_CATALOG:
    case USFX_ELEMENT_DESCRIPTION:
    case USFX_ELEMENT_SIZE:
    case USFX_ELEMENT_LOCATION:
    case USFX_ELEMENT_COPYRIGHT:
    case USFX_ELEMENT_REFERENCE:
    case USFX_ELEMENT_CAPTION:
        return true;
    default:
        return false;
    }
}

static bool usfm_is_note(uint32_t element)
{
    return element == USFX_ELEMENT_F || element == USFX_ELEMENT_EF
        || element == USFX_ELEMENT_X || element == USFX_ELEMENT_EX;
}

static void usfm_push(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    assert(renderer->open_depth < USFX_DEPTH_MAX);
    renderer->element_stack[renderer->open_depth] = element;
    renderer->blob_stack[renderer->open_depth] = blob_offset_bytes;
    renderer->open_depth += 1;
    renderer->common.current_element = element;
}

static bool usfm_at_line_start(const usfm_renderer *renderer)
{
    assert(renderer != NULL);
    if (renderer->common.out_length_bytes == 0) {
        return true;
    }
    return renderer->common.out_bytes[renderer->common.out_length_bytes - 1] == '\n';
}

static void usfm_ensure_line_start(usfm_renderer *renderer)
{
    assert(renderer != NULL);
    if (!usfm_at_line_start(renderer)) {
        USFM_PUT(renderer, "\n");
    }
}

static void usfm_ensure_space(usfm_renderer *renderer)
{
    assert(renderer != NULL);
    if (renderer->common.out_length_bytes == 0) {
        return;
    }
    char last = renderer->common.out_bytes[renderer->common.out_length_bytes - 1];
    if (last != ' ' && last != '\n') {
        USFM_PUT(renderer, " ");
    }
}

static void usfm_put_marker(usfm_renderer *renderer, const char *marker,
    uint32_t marker_length_bytes)
{
    assert(renderer != NULL);
    assert(marker != NULL);
    assert(marker_length_bytes > 0);
    USFM_PUT(renderer, "\\");
    usfx_render_put_bytes(&renderer->common, marker, marker_length_bytes);
}

static bool usfm_level(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes, uint32_t default_level, uint32_t *level_out)
{
    assert(renderer != NULL);
    assert(level_out != NULL);
    const char *value = NULL;
    uint32_t value_length_bytes = 0;
    *level_out = default_level;
    if (!usfx_render_attribute_find(renderer->common.doc, blob_offset_bytes,
            USFX_ATTRIBUTE_LEVEL, &value, &value_length_bytes)) {
        return default_level != 0;
    }
    const char *decoded = NULL;
    uint32_t decoded_length_bytes = 0;
    if (!usfx_render_decode_attribute(&renderer->common, value, value_length_bytes, element,
            &decoded, &decoded_length_bytes)) {
        return false;
    }
    uint32_t level = 0;
    if (decoded_length_bytes == 0) {
        return false;
    }
    for (uint32_t index = 0; index < decoded_length_bytes; index += 1) {
        unsigned char byte = (unsigned char)decoded[index];
        if (byte < '0' || byte > '9') {
            return false;
        }
        uint32_t digit = (uint32_t)(byte - '0');
        // An overlong level attribute is bad data, not a level that wraps to a
        // smaller marker; reject it before the multiplication can overflow.
        if (level > (UINT32_MAX - digit) / 10) {
            return false;
        }
        level = level * 10 + digit;
    }
    *level_out = level;
    return true;
}

static void usfm_put_id(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    const char *value = NULL;
    uint32_t value_length_bytes = 0;
    if (!usfx_render_attribute_find(renderer->common.doc, blob_offset_bytes,
            USFX_ATTRIBUTE_ID, &value, &value_length_bytes)) {
        return;
    }
    const char *decoded = NULL;
    uint32_t decoded_length_bytes = 0;
    if (!usfx_render_decode_attribute(&renderer->common, value, value_length_bytes, element,
            &decoded, &decoded_length_bytes)) {
        return;
    }
    usfx_render_put_usfm_text(&renderer->common, decoded, decoded_length_bytes);
}

static void usfm_put_attribute(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes, uint32_t attribute, const char *name)
{
    assert(renderer != NULL);
    assert(name != NULL);
    if (renderer->common.status != USFX_OK) {
        return;
    }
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
    USFM_PUT(renderer, "|");
    usfx_render_put_bytes(&renderer->common, name, (uint32_t)strlen(name));
    USFM_PUT(renderer, "=\"");
    (void)usfx_render_put_usfm_attribute_value(&renderer->common, decoded,
        decoded_length_bytes, element);
    USFM_PUT(renderer, "\"");
}

static void usfm_put_word_attributes(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    const char *value = NULL;
    uint32_t value_length_bytes = 0;
    if (usfx_render_attribute_find(renderer->common.doc, blob_offset_bytes,
            USFX_ATTRIBUTE_STRONG, &value, &value_length_bytes)) {
        usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_STRONG,
            "strong");
    } else {
        usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_S,
            "strong");
    }
    if (usfx_render_attribute_find(renderer->common.doc, blob_offset_bytes,
            USFX_ATTRIBUTE_LEMMA, &value, &value_length_bytes)) {
        usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_LEMMA,
            "lemma");
    } else {
        usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_L,
            "lemma");
    }
    if (usfx_render_attribute_find(renderer->common.doc, blob_offset_bytes,
            USFX_ATTRIBUTE_M, &value, &value_length_bytes)) {
        usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_M,
            "morph");
    } else {
        usfm_put_attribute(renderer, element, blob_offset_bytes,
            USFX_ATTRIBUTE_X_MORPH, "morph");
    }
    usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_GLOSS, "gloss");
    usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_PLURAL,
        "plural");
    usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_SRCLOC,
        "srcloc");
    usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_SRC, "src");
    usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_WHO, "who");
    usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_LINK_HREF,
        "link-href");
    usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_LINK_TITLE,
        "link-title");
    usfm_put_attribute(renderer, element, blob_offset_bytes, USFX_ATTRIBUTE_LINK_ID,
        "link-id");
}

static void usfm_start_note(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    const char *name = usfx_element_name(element);
    assert(name != NULL);
    usfm_put_marker(renderer, name, (uint32_t)strlen(name));
    const char *value = NULL;
    uint32_t value_length_bytes = 0;
    if (usfx_render_attribute_find(renderer->common.doc, blob_offset_bytes,
            USFX_ATTRIBUTE_CALLER, &value, &value_length_bytes)) {
        const char *decoded = NULL;
        uint32_t decoded_length_bytes = 0;
        if (!usfx_render_decode_attribute(&renderer->common, value, value_length_bytes,
                element, &decoded, &decoded_length_bytes)) {
            return;
        }
        if (decoded_length_bytes == 0) {
            // USFX leaves caller="" in a few notes; the schema default and the
            // reference USFM both mean the automatic caller.
            USFM_PUT(renderer, " +");
        } else if (!(decoded_length_bytes == 1 && decoded[0] == '-')) {
            USFM_PUT(renderer, " ");
            usfx_render_put_usfm_text(&renderer->common, decoded, decoded_length_bytes);
        }
    }
    USFM_PUT(renderer, " ");
}

static void usfm_start_figure_field(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    assert(renderer->figure_depth > 0);
    switch (element) {
    case USFX_ELEMENT_CATALOG:
        USFM_PUT(renderer, "|src=\"");
        renderer->figure_field_quoted = true;
        break;
    case USFX_ELEMENT_SIZE:
        USFM_PUT(renderer, "|size=\"");
        renderer->figure_field_quoted = true;
        break;
    case USFX_ELEMENT_LOCATION:
        USFM_PUT(renderer, "|loc=\"");
        renderer->figure_field_quoted = true;
        break;
    case USFX_ELEMENT_COPYRIGHT:
        USFM_PUT(renderer, "|copy=\"");
        renderer->figure_field_quoted = true;
        break;
    case USFX_ELEMENT_CAPTION:
        USFM_PUT(renderer, "|cap=\"");
        renderer->figure_field_quoted = true;
        break;
    case USFX_ELEMENT_REFERENCE:
        USFM_PUT(renderer, "|ref=\"");
        renderer->figure_field_quoted = true;
        break;
    default:
        return;
    }
    renderer->figure_field_element = element;
    // Every field handled above is a quoted USFM attribute; descriptions are
    // suppressed before this point, so they never reach this switch.
    (void)blob_offset_bytes;
}

static bool usfm_start_header(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    assert(element > USFX_ELEMENT_NONE);
    switch (element) {
    case USFX_ELEMENT_ID:
        usfm_ensure_line_start(renderer);
        USFM_PUT(renderer, "\\id ");
        usfm_put_id(renderer, element, blob_offset_bytes);
        USFM_PUT(renderer, " ");
        return true;
    case USFX_ELEMENT_H:
        usfm_ensure_line_start(renderer);
        USFM_PUT(renderer, "\\h ");
        return true;
    case USFX_ELEMENT_TOC:
    case USFX_ELEMENT_TOCA: {
        uint32_t level = 1;
        (void)usfm_level(renderer, element, blob_offset_bytes, 1, &level);
        usfm_ensure_line_start(renderer);
        if (element == USFX_ELEMENT_TOC) {
            USFM_PUT(renderer, "\\toc");
        } else {
            USFM_PUT(renderer, "\\toca");
        }
        usfx_render_put_decimal(&renderer->common, level);
        USFM_PUT(renderer, " ");
        return true;
    }
    case USFX_ELEMENT_IDE:
        usfm_ensure_line_start(renderer);
        USFM_PUT(renderer, "\\ide ");
        const char *value = NULL;
        uint32_t value_length_bytes = 0;
        if (usfx_render_attribute_find(renderer->common.doc, blob_offset_bytes,
                USFX_ATTRIBUTE_CHARSET, &value, &value_length_bytes)) {
            const char *decoded = NULL;
            uint32_t decoded_length_bytes = 0;
            if (usfx_render_decode_attribute(&renderer->common, value, value_length_bytes,
                    element, &decoded, &decoded_length_bytes)) {
                usfx_render_put_usfm_text(&renderer->common, decoded, decoded_length_bytes);
            }
        }
        return true;
    case USFX_ELEMENT_REM:
    case USFX_ELEMENT_USFM: {
        const char *name = usfx_element_name(element);
        assert(name != NULL);
        usfm_ensure_line_start(renderer);
        usfm_put_marker(renderer, name, (uint32_t)strlen(name));
        USFM_PUT(renderer, " ");
        return true;
    }
    case USFX_ELEMENT_NDX:
        USFM_PUT(renderer, "\\ndx ");
        return true;
    case USFX_ELEMENT_PERIPH:
        usfm_ensure_line_start(renderer);
        USFM_PUT(renderer, "\\periph ");
        return true;
    default:
        return false;
    }
}

static bool usfm_start_verse_or_note(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    assert(element > USFX_ELEMENT_NONE);
    if (element == USFX_ELEMENT_C || element == USFX_ELEMENT_CP) {
        usfm_ensure_line_start(renderer);
        usfm_put_marker(renderer, element == USFX_ELEMENT_C ? "c" : "cp",
            element == USFX_ELEMENT_C ? 1 : 2);
        USFM_PUT(renderer, " ");
        usfm_put_id(renderer, element, blob_offset_bytes);
        USFM_PUT(renderer, "\n");
        renderer->ignore_depth = 1;
        return true;
    }
    if (element == USFX_ELEMENT_V) {
        usfm_ensure_line_start(renderer);
        USFM_PUT(renderer, "\\v ");
        usfm_put_id(renderer, element, blob_offset_bytes);
        USFM_PUT(renderer, " ");
        renderer->ignore_depth = 1;
        return true;
    }
    if (element == USFX_ELEMENT_VE) {
        renderer->ignore_depth = 1;
        return true;
    }
    if (element == USFX_ELEMENT_B) {
        usfm_ensure_line_start(renderer);
        USFM_PUT(renderer, "\\b\n");
        renderer->ignore_depth = 1;
        return true;
    }
    if (element == USFX_ELEMENT_CA || element == USFX_ELEMENT_VA
        || element == USFX_ELEMENT_VP) {
        const char *name = usfx_element_name(element);
        assert(name != NULL);
        usfm_put_marker(renderer, name, (uint32_t)strlen(name));
        USFM_PUT(renderer, " ");
        return true;
    }
    if (usfm_is_note(element)) {
        usfm_start_note(renderer, element, blob_offset_bytes);
        return true;
    }
    if (usfm_is_note_field(element)) {
        const char *name = usfx_element_name(element);
        assert(name != NULL);
        usfm_ensure_space(renderer);
        usfm_put_marker(renderer, name, (uint32_t)strlen(name));
        USFM_PUT(renderer, " ");
        return true;
    }
    if (element == USFX_ELEMENT_W) {
        USFM_PUT(renderer, "\\w ");
        return true;
    }
    return false;
}

static bool usfm_start_table_or_figure(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    assert(element > USFX_ELEMENT_NONE);
    if (element == USFX_ELEMENT_REF || element == USFX_ELEMENT_JMP
        || element == USFX_ELEMENT_SIDEBAR) {
        return true;
    }
    if (element == USFX_ELEMENT_MILESTONE) {
        const char *value = NULL;
        uint32_t value_length_bytes = 0;
        if (usfx_render_attribute_find(renderer->common.doc, blob_offset_bytes,
                USFX_ATTRIBUTE_SFM, &value, &value_length_bytes)) {
            const char *decoded = NULL;
            uint32_t decoded_length_bytes = 0;
            if (!usfx_render_decode_attribute(&renderer->common, value, value_length_bytes,
                    element, &decoded, &decoded_length_bytes)) {
                return true;
            }
            usfm_put_marker(renderer, decoded, decoded_length_bytes);
        } else {
            USFM_PUT(renderer, "\\milestone");
        }
        USFM_PUT(renderer, " ");
        return true;
    }
    if (element == USFX_ELEMENT_TABLE) {
        return true;
    }
    if (element == USFX_ELEMENT_TR) {
        usfm_ensure_line_start(renderer);
        USFM_PUT(renderer, "\\tr ");
        return true;
    }
    if (element == USFX_ELEMENT_TH || element == USFX_ELEMENT_THR
        || element == USFX_ELEMENT_TC || element == USFX_ELEMENT_TCR) {
        uint32_t level = 0;
        bool has_level = usfm_level(renderer, element, blob_offset_bytes, 0, &level);
        const char *name = usfx_element_name(element);
        assert(name != NULL);
        usfm_ensure_space(renderer);
        usfm_put_marker(renderer, name, (uint32_t)strlen(name));
        if (has_level) {
            usfx_render_put_decimal(&renderer->common, level);
        }
        USFM_PUT(renderer, " ");
        return true;
    }
    if (element == USFX_ELEMENT_FIG) {
        USFM_PUT(renderer, "\\fig ");
        renderer->figure_depth += 1;
        return true;
    }
    return false;
}

static void usfm_start(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    assert(element > USFX_ELEMENT_NONE);
    assert(element < USFX_ELEMENT_COUNT);
    usfm_push(renderer, element, blob_offset_bytes);
    if (renderer->ignore_depth > 0) {
        renderer->ignore_depth += 1;
        return;
    }
    if (renderer->figure_depth > 0 && element != USFX_ELEMENT_FIG) {
        usfm_start_figure_field(renderer, element, blob_offset_bytes);
        return;
    }
    if (element == USFX_ELEMENT_BOOK || element == USFX_ELEMENT_USFX) {
        return;
    }
    if (usfm_is_suppressed(element)) {
        renderer->ignore_depth = 1;
        return;
    }
    if (usfm_start_header(renderer, element, blob_offset_bytes)) {
        return;
    }
    if (usfm_start_verse_or_note(renderer, element, blob_offset_bytes)) {
        return;
    }
    if (usfm_start_table_or_figure(renderer, element, blob_offset_bytes)) {
        return;
    }
    const char *marker = NULL;
    uint32_t marker_length_bytes = 0;
    if (!usfx_render_marker(&renderer->common, element, blob_offset_bytes, &marker,
            &marker_length_bytes)) {
        return;
    }
    if (usfm_is_paragraph(element)) {
        usfm_ensure_line_start(renderer);
        usfm_put_marker(renderer, marker, marker_length_bytes);
        USFM_PUT(renderer, " ");
    } else {
        usfm_put_marker(renderer, marker, marker_length_bytes);
        USFM_PUT(renderer, " ");
    }
}

static bool usfm_end_no_closure(uint32_t element)
{
    switch (element) {
    case USFX_ELEMENT_BOOK:
    case USFX_ELEMENT_C:
    case USFX_ELEMENT_CP:
    case USFX_ELEMENT_V:
    case USFX_ELEMENT_VE:
    case USFX_ELEMENT_B:
    case USFX_ELEMENT_REF:
    case USFX_ELEMENT_JMP:
    case USFX_ELEMENT_SIDEBAR:
    case USFX_ELEMENT_MILESTONE:
    case USFX_ELEMENT_TABLE:
    case USFX_ELEMENT_TH:
    case USFX_ELEMENT_THR:
    case USFX_ELEMENT_TC:
    case USFX_ELEMENT_TCR:
        return true;
    default:
        return false;
    }
}

static bool usfm_end_header(usfm_renderer *renderer, uint32_t element)
{
    assert(renderer != NULL);
    if (element == USFX_ELEMENT_ID || element == USFX_ELEMENT_H
        || element == USFX_ELEMENT_TOC || element == USFX_ELEMENT_TOCA
        || element == USFX_ELEMENT_IDE || element == USFX_ELEMENT_REM
        || element == USFX_ELEMENT_USFM || element == USFX_ELEMENT_PERIPH) {
        USFM_PUT(renderer, "\n");
        return true;
    }
    if (element == USFX_ELEMENT_NDX) {
        USFM_PUT(renderer, "\\ndx*");
        return true;
    }
    return false;
}

static void usfm_end_closing(usfm_renderer *renderer, uint32_t element,
    uint32_t blob_offset_bytes)
{
    assert(renderer != NULL);
    assert(element > USFX_ELEMENT_NONE);
    if (element == USFX_ELEMENT_CA || element == USFX_ELEMENT_VA
        || element == USFX_ELEMENT_VP) {
        const char *name = usfx_element_name(element);
        assert(name != NULL);
        USFM_PUT(renderer, "\\");
        usfx_render_put_bytes(&renderer->common, name, (uint32_t)strlen(name));
        USFM_PUT(renderer, "*");
        return;
    }
    if (usfm_is_note(element)) {
        const char *name = usfx_element_name(element);
        assert(name != NULL);
        USFM_PUT(renderer, "\\");
        usfx_render_put_bytes(&renderer->common, name, (uint32_t)strlen(name));
        USFM_PUT(renderer, "*");
        return;
    }
    if (element == USFX_ELEMENT_W) {
        usfm_put_word_attributes(renderer, element, blob_offset_bytes);
        USFM_PUT(renderer, "\\w*");
        return;
    }
    if (usfm_is_paragraph(element)) {
        USFM_PUT(renderer, "\n");
        return;
    }
    const char *marker = NULL;
    uint32_t marker_length_bytes = 0;
    if (!usfx_render_marker(&renderer->common, element, blob_offset_bytes, &marker,
            &marker_length_bytes)) {
        return;
    }
    USFM_PUT(renderer, "\\");
    usfx_render_put_bytes(&renderer->common, marker, marker_length_bytes);
    USFM_PUT(renderer, "*");
}

static void usfm_end(usfm_renderer *renderer, uint32_t element)
{
    assert(renderer != NULL);
    assert(renderer->open_depth > 0);
    renderer->open_depth -= 1;
    assert(renderer->element_stack[renderer->open_depth] == element);
    uint32_t blob_offset_bytes = renderer->blob_stack[renderer->open_depth];
    renderer->common.current_element = renderer->open_depth > 0
        ? renderer->element_stack[renderer->open_depth - 1]
        : USFX_ELEMENT_NONE;
    if (renderer->ignore_depth > 0) {
        renderer->ignore_depth -= 1;
        return;
    }
    if (element == USFX_ELEMENT_FIG) {
        USFM_PUT(renderer, "\\fig*");
        assert(renderer->figure_depth > 0);
        renderer->figure_depth -= 1;
        return;
    }
    if (renderer->figure_depth > 0) {
        if (element == renderer->figure_field_element) {
            if (renderer->figure_field_quoted) {
                USFM_PUT(renderer, "\"");
            }
            renderer->figure_field_element = USFX_ELEMENT_NONE;
            renderer->figure_field_quoted = false;
        }
        return;
    }
    if (usfm_is_note_field(element)) {
        return;
    }
    if (usfm_end_no_closure(element)) {
        return;
    }
    if (element == USFX_ELEMENT_TR) {
        USFM_PUT(renderer, "\n");
        return;
    }
    if (usfm_end_header(renderer, element)) {
        return;
    }
    usfm_end_closing(renderer, element, blob_offset_bytes);
}

static void usfm_text(usfm_renderer *renderer, const char *bytes, uint32_t length_bytes)
{
    assert(renderer != NULL);
    assert(bytes != NULL || length_bytes == 0);
    if (renderer->ignore_depth > 0 || length_bytes == 0) {
        return;
    }
    usfx_render_put_usfm_text(&renderer->common, bytes, length_bytes);
}

static usfx_status usfm_walk(usfm_renderer *renderer, uint32_t first_record,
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
            usfm_text(renderer, bytes, length_bytes);
        } else if (record->op == USFX_RECORD_ELEMENT_END) {
            usfm_end(renderer, record->payload);
        } else {
            assert(record->op >= USFX_RECORD_ELEMENT_START_MIN);
            assert(record->op <= USFX_RECORD_ELEMENT_START_MAX);
            usfm_start(renderer, record->op, record->payload);
        }
    }
    return renderer->common.status;
}

usfx_status usfx_render_usfm(const usfx_doc *doc, uint32_t book_index,
    char *out_buffer, uint32_t out_capacity_bytes,
    uint32_t *usfm_length_bytes_out, usfx_diag *diag_out)
{
    assert(doc != NULL);
    assert(usfm_length_bytes_out != NULL);
    assert(book_index < doc->book_count);
    assert(doc->books[book_index].record_offset < doc->books[book_index].record_end);

    usfm_renderer renderer = {0};
    usfx_render_state_init(&renderer.common, doc, out_buffer, out_capacity_bytes,
        USFX_ERR_USFM_OVERFLOW, diag_out);
    const usfx_book_entry *book = &doc->books[book_index];
    (void)usfm_walk(&renderer, book->record_offset, book->record_end);
    if (renderer.common.status == USFX_OK && renderer.common.out_length_bytes > 0
        && renderer.common.out_bytes[renderer.common.out_length_bytes - 1] != '\n') {
        USFM_PUT(&renderer, "\n");
    }
    return usfx_render_finish(&renderer.common, usfm_length_bytes_out);
}
