// render_common.c — bounded output, pool access, and attribute decoding shared
// by the M3 renderers.
//
// The renderers differ in how they map elements, but they agree completely on
// how to read a record stream and how to write bytes. Keeping that agreement in
// one file means the HTML and USFM projections cannot disagree about pool
// layout, escaping, attribute decoding, or overflow semantics.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include "internal.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

// One raw attribute at a time. Both renderers are single-threaded and
// non-reentrant, exactly like usfx_parse, so a shared scratch is honest and
// avoids two 16 KiB statics. Callers must finish using a decoded span before
// decoding the next attribute.
static char attribute_scratch[USFX_TEXT_BYTES_MAX];

static uint32_t render_pad4(uint32_t length_bytes)
{
    assert(length_bytes <= UINT32_MAX - 3);
    return (length_bytes + 3) & ~UINT32_C(3);
}

void usfx_render_state_init(usfx_render_state *state, const usfx_doc *doc,
    char *out_buffer, uint32_t out_capacity_bytes, usfx_status overflow_status,
    usfx_diag *diag_out)
{
    assert(state != NULL);
    assert(out_buffer != NULL || out_capacity_bytes == 0);
    assert(overflow_status == USFX_ERR_HTML_OVERFLOW
        || overflow_status == USFX_ERR_USFM_OVERFLOW);
    // Document-independent fragments such as lexicon popups reuse this state
    // with no compiled doc. Pool readers assert doc before touching it, so a
    // popup that only emits caller-owned spans can safely pass NULL here.
    state->doc = doc;
    state->out_bytes = out_buffer;
    state->out_capacity_bytes = out_capacity_bytes;
    state->out_length_bytes = 0;
    state->status = USFX_OK;
    state->overflow_status = overflow_status;
    state->diag_out = diag_out;
    state->record_index = 0;
    state->current_element = USFX_ELEMENT_NONE;
    state->error_record_index = 0;
    state->error_element = USFX_ELEMENT_NONE;
    if (diag_out != NULL) {
        *diag_out = (usfx_diag){0};
    }
}

void usfx_render_fail(usfx_render_state *state, usfx_status status, uint32_t element)
{
    assert(state != NULL);
    assert(status != USFX_OK);
    assert(state->status == USFX_OK);
    assert(element < USFX_ELEMENT_COUNT);
    state->status = status;
    state->error_record_index = state->record_index;
    state->error_element = element;
}

usfx_status usfx_render_finish(usfx_render_state *state, uint32_t *length_bytes_out)
{
    assert(state != NULL);
    assert(length_bytes_out != NULL);
    if (state->status == USFX_OK) {
        if (state->out_length_bytes < state->out_capacity_bytes) {
            assert(state->out_bytes != NULL);
            state->out_bytes[state->out_length_bytes] = '\0';
        }
        *length_bytes_out = state->out_length_bytes;
        return USFX_OK;
    }
    assert(state->status != USFX_OK);
    if (state->diag_out != NULL) {
        state->diag_out->line = 0;
        state->diag_out->column = 0;
        state->diag_out->byte_offset = state->error_record_index;
        state->diag_out->element = state->error_element;
    }
    return state->status;
}

void usfx_render_put_bytes(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes)
{
    assert(state != NULL);
    assert(bytes != NULL || length_bytes == 0);
    if (state->status != USFX_OK || length_bytes == 0) {
        return;
    }
    assert(state->out_length_bytes <= state->out_capacity_bytes);
    if (length_bytes > state->out_capacity_bytes - state->out_length_bytes) {
        usfx_render_fail(state, state->overflow_status, state->current_element);
        return;
    }
    assert(state->out_bytes != NULL);
    memcpy(state->out_bytes + state->out_length_bytes, bytes, length_bytes);
    state->out_length_bytes += length_bytes;
}

void usfx_render_put_decimal(usfx_render_state *state, uint32_t value)
{
    assert(state != NULL);
    char digits[10];
    assert(sizeof(digits) == 10);
    uint32_t count = 0;
    do {
        digits[count] = (char)('0' + (value % 10));
        count += 1;
        value /= 10;
    } while (value > 0 && count < (uint32_t)sizeof(digits));
    assert(count > 0);
    assert(count <= (uint32_t)sizeof(digits));
    char ordered[10];
    for (uint32_t index = 0; index < count; index += 1) {
        ordered[index] = digits[count - 1 - index];
    }
    usfx_render_put_bytes(state, ordered, count);
}

// Emit a run of plain bytes, replacing one special byte. Runs keep the hot path
// (prose) in memcpy-sized chunks instead of one call per byte.
static void render_put_replacement(usfx_render_state *state, const char *bytes,
    uint32_t run_start, uint32_t run_end, const char *replacement,
    uint32_t replacement_length)
{
    assert(state != NULL);
    assert(run_start <= run_end);
    assert(replacement != NULL);
    assert(replacement_length > 0);
    if (run_end > run_start) {
        usfx_render_put_bytes(state, bytes + run_start, run_end - run_start);
    }
    usfx_render_put_bytes(state, replacement, replacement_length);
}

static bool render_is_control(char byte)
{
    unsigned char value = (unsigned char)byte;
    if (value < 0x20) {
        if (value == '\t' || value == '\n' || value == '\r') {
            return false;
        }
        return true;
    }
    return false;
}

static void render_put_escaped(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes, bool attribute)
{
    assert(state != NULL);
    assert(bytes != NULL || length_bytes == 0);
    const char *replacement = "\xEF\xBF\xBD"; // U+FFFD
    uint32_t run_start = 0;
    for (uint32_t index = 0; index < length_bytes; index += 1) {
        char byte = bytes[index];
        if (render_is_control(byte)) {
            render_put_replacement(state, bytes, run_start, index, replacement, 3);
            run_start = index + 1;
        } else if (byte == '&') {
            render_put_replacement(state, bytes, run_start, index, "&amp;", 5);
            run_start = index + 1;
        } else if (byte == '<') {
            render_put_replacement(state, bytes, run_start, index, "&lt;", 4);
            run_start = index + 1;
        } else if (byte == '>') {
            render_put_replacement(state, bytes, run_start, index, "&gt;", 4);
            run_start = index + 1;
        } else if (attribute && byte == '"') {
            render_put_replacement(state, bytes, run_start, index, "&quot;", 6);
            run_start = index + 1;
        } else if (attribute && byte == '\'') {
            render_put_replacement(state, bytes, run_start, index, "&#39;", 5);
            run_start = index + 1;
        }
    }
    if (run_start < length_bytes) {
        usfx_render_put_bytes(state, bytes + run_start, length_bytes - run_start);
    }
}

void usfx_render_put_html_text(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes)
{
    assert(state != NULL);
    assert(bytes != NULL || length_bytes == 0);
    render_put_escaped(state, bytes, length_bytes, false);
}

static bool render_lexicon_space(char byte)
{
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
}

static bool render_lexicon_letter(char byte)
{
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
}

// Pure leaf: the word before the whitespace must be one of the four dictionary
// cue words. Comparing whole words is what keeps "seeforest" and "before" from
// borrowing an anchor from "see" and "for".
static bool render_lexicon_cue(const char *bytes, uint32_t length_bytes)
{
    assert(bytes != NULL || length_bytes == 0);
    static const char *const cues[] = { "from", "see", "of", "for" };
    for (uint32_t index = 0; index < 4; index += 1) {
        const char *cue = cues[index];
        uint32_t cue_length = (uint32_t)strlen(cue);
        if (cue_length != length_bytes) {
            continue;
        }
        uint32_t matched = 0;
        for (uint32_t offset = 0; offset < cue_length; offset += 1) {
            char byte = bytes[offset];
            if (byte >= 'A' && byte <= 'Z') {
                byte = (char)(byte - 'A' + 'a');
            }
            if (byte == cue[offset]) {
                matched += 1;
            }
        }
        if (matched == cue_length) {
            return true;
        }
    }
    return false;
}

// Pure leaf: returns the length of the digit run at digits_start when a cue
// word ends just before the whitespace preceding it, otherwise zero. A run of
// six or more digits is never linked, so a long numeric token is never clipped
// into a partial Strong's code.
static uint32_t render_lexicon_anchor_digits(const char *bytes,
    uint32_t length_bytes, uint32_t digits_start)
{
    assert(bytes != NULL || length_bytes == 0);
    assert(digits_start < length_bytes);
    uint32_t digits = 0;
    while (digits_start + digits < length_bytes && digits < 6
        && bytes[digits_start + digits] >= '0'
        && bytes[digits_start + digits] <= '9') {
        digits += 1;
    }
    if (digits == 0 || digits > 5) {
        return 0;
    }
    if (digits_start + digits < length_bytes
        && bytes[digits_start + digits] >= '0'
        && bytes[digits_start + digits] <= '9') {
        return 0;
    }
    uint32_t whitespace_start = digits_start;
    while (whitespace_start > 0
        && render_lexicon_space(bytes[whitespace_start - 1])) {
        whitespace_start -= 1;
    }
    if (whitespace_start == digits_start) {
        return 0;
    }
    uint32_t word_start = whitespace_start;
    while (word_start > 0 && render_lexicon_letter(bytes[word_start - 1])) {
        word_start -= 1;
    }
    if (!render_lexicon_cue(bytes + word_start, whitespace_start - word_start)) {
        return 0;
    }
    return digits;
}

void usfx_render_put_lexicon_text(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes, bool hebrew)
{
    assert(state != NULL);
    assert(bytes != NULL || length_bytes == 0);
    static const char anchor_open[] = "<a class=\"lexicon-ref\" href=\"#";
    uint32_t segment_start = 0;
    uint32_t index = 0;
    while (index < length_bytes) {
        // The emit cursor never overtakes the read cursor: we only flush text
        // we have already scanned, and every anchor consumes its digit run.
        assert(segment_start <= index);
        assert(index <= length_bytes);
        if (bytes[index] < '0' || bytes[index] > '9') {
            index += 1;
            continue;
        }
        uint32_t digits = render_lexicon_anchor_digits(bytes, length_bytes, index);
        if (digits == 0) {
            index += 1;
            continue;
        }
        render_put_escaped(state, bytes + segment_start, index - segment_start,
            false);
        usfx_render_put_bytes(state, anchor_open,
            (uint32_t)(sizeof(anchor_open) - 1));
        usfx_render_put_bytes(state, hebrew ? "H" : "G", 1);
        usfx_render_put_bytes(state, bytes + index, digits);
        usfx_render_put_bytes(state, "\">", 2);
        usfx_render_put_bytes(state, bytes + index, digits);
        usfx_render_put_bytes(state, "</a>", 4);
        index += digits;
        segment_start = index;
    }
    render_put_escaped(state, bytes + segment_start, length_bytes - segment_start,
        false);
    assert(segment_start <= length_bytes);
}

void usfx_render_put_html_attribute(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes)
{
    assert(state != NULL);
    assert(bytes != NULL || length_bytes == 0);
    render_put_escaped(state, bytes, length_bytes, true);
}

void usfx_render_put_html_class(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes)
{
    assert(state != NULL);
    assert(bytes != NULL || length_bytes == 0);
    uint32_t run_start = 0;
    for (uint32_t index = 0; index < length_bytes; index += 1) {
        char byte = bytes[index];
        bool safe = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z')
            || (byte >= '0' && byte <= '9') || byte == '_' || byte == '-';
        if (!safe) {
            render_put_replacement(state, bytes, run_start, index, "-", 1);
            run_start = index + 1;
        }
    }
    if (run_start < length_bytes) {
        usfx_render_put_bytes(state, bytes + run_start, length_bytes - run_start);
    }
}

void usfx_render_put_usfm_text(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes)
{
    assert(state != NULL);
    assert(bytes != NULL || length_bytes == 0);
    const char *replacement = "\xEF\xBF\xBD";
    uint32_t run_start = 0;
    for (uint32_t index = 0; index < length_bytes; index += 1) {
        if (render_is_control(bytes[index])) {
            render_put_replacement(state, bytes, run_start, index, replacement, 3);
            run_start = index + 1;
        }
    }
    if (run_start < length_bytes) {
        usfx_render_put_bytes(state, bytes + run_start, length_bytes - run_start);
    }
}

bool usfx_render_put_usfm_attribute_value(usfx_render_state *state,
    const char *bytes, uint32_t length_bytes, uint32_t element)
{
    assert(state != NULL);
    assert(bytes != NULL || length_bytes == 0);
    assert(element < USFX_ELEMENT_COUNT);
    if (state->status != USFX_OK) {
        return false;
    }
    for (uint32_t index = 0; index < length_bytes; index += 1) {
        char byte = bytes[index];
        if (byte == '"' || byte == '|' || byte == '\r' || byte == '\n') {
            usfx_render_fail(state, USFX_ERR_RENDER_ATTRIBUTE, element);
            return false;
        }
    }
    usfx_render_put_bytes(state, bytes, length_bytes);
    return state->status == USFX_OK;
}

uint32_t usfx_render_pool_u32(const usfx_doc *doc, uint32_t offset_bytes)
{
    assert(doc != NULL);
    assert(offset_bytes <= doc->pool_length_bytes);
    assert(doc->pool_length_bytes - offset_bytes >= 4);
    uint32_t value = 0;
    memcpy(&value, doc->pool + offset_bytes, sizeof(value));
    return value;
}

void usfx_render_text_span(const usfx_doc *doc, uint32_t offset_bytes,
    const char **bytes_out, uint32_t *length_bytes_out)
{
    assert(doc != NULL);
    assert(bytes_out != NULL);
    assert(length_bytes_out != NULL);
    uint32_t length_bytes = usfx_render_pool_u32(doc, offset_bytes);
    assert(offset_bytes + 4 <= doc->pool_length_bytes);
    assert(length_bytes <= doc->pool_length_bytes - (offset_bytes + 4));
    *bytes_out = doc->pool + offset_bytes + 4;
    *length_bytes_out = length_bytes;
}

uint32_t usfx_render_attribute_count(const usfx_doc *doc, uint32_t blob_offset_bytes)
{
    assert(doc != NULL);
    if (blob_offset_bytes == USFX_POOL_OFFSET_NONE) {
        return 0;
    }
    assert(blob_offset_bytes < doc->pool_length_bytes);
    return usfx_render_pool_u32(doc, blob_offset_bytes);
}

bool usfx_render_attribute_at(const usfx_doc *doc, uint32_t blob_offset_bytes,
    uint32_t attribute_index, uint32_t *name_out, const char **value_bytes_out,
    uint32_t *value_length_bytes_out)
{
    assert(doc != NULL);
    assert(name_out != NULL);
    assert(value_bytes_out != NULL);
    assert(value_length_bytes_out != NULL);
    uint32_t count = usfx_render_attribute_count(doc, blob_offset_bytes);
    if (attribute_index >= count) {
        return false;
    }
    uint32_t cursor_bytes = blob_offset_bytes + 4;
    for (uint32_t index = 0; index < attribute_index; index += 1) {
        (void)usfx_render_pool_u32(doc, cursor_bytes);
        uint32_t length_bytes = usfx_render_pool_u32(doc, cursor_bytes + 4);
        cursor_bytes += 8 + render_pad4(length_bytes);
    }
    uint32_t name = usfx_render_pool_u32(doc, cursor_bytes);
    uint32_t length_bytes = usfx_render_pool_u32(doc, cursor_bytes + 4);
    assert(cursor_bytes + 8 <= doc->pool_length_bytes);
    assert(length_bytes <= doc->pool_length_bytes - (cursor_bytes + 8));
    *name_out = name;
    *value_bytes_out = doc->pool + cursor_bytes + 8;
    *value_length_bytes_out = length_bytes;
    return true;
}

bool usfx_render_attribute_find(const usfx_doc *doc, uint32_t blob_offset_bytes,
    uint32_t name, const char **value_bytes_out, uint32_t *value_length_bytes_out)
{
    assert(doc != NULL);
    assert(value_bytes_out != NULL);
    assert(value_length_bytes_out != NULL);
    uint32_t count = usfx_render_attribute_count(doc, blob_offset_bytes);
    for (uint32_t index = 0; index < count; index += 1) {
        uint32_t candidate = 0;
        const char *value = NULL;
        uint32_t length_bytes = 0;
        if (!usfx_render_attribute_at(doc, blob_offset_bytes, index, &candidate,
                &value, &length_bytes)) {
            return false;
        }
        if (candidate == name) {
            *value_bytes_out = value;
            *value_length_bytes_out = length_bytes;
            return true;
        }
    }
    return false;
}

bool usfx_render_decode_attribute(usfx_render_state *state, const char *raw_bytes,
    uint32_t raw_length_bytes, uint32_t element, const char **bytes_out,
    uint32_t *length_bytes_out)
{
    assert(state != NULL);
    assert(raw_bytes != NULL || raw_length_bytes == 0);
    assert(bytes_out != NULL);
    assert(length_bytes_out != NULL);
    if (state->status != USFX_OK) {
        return false;
    }
    if (raw_length_bytes > USFX_TEXT_BYTES_MAX) {
        usfx_render_fail(state, USFX_ERR_RENDER_ATTRIBUTE, element);
        return false;
    }
    uint32_t decoded_length_bytes = 0;
    usfx_status status = usfx_entity_decode(attribute_scratch, USFX_TEXT_BYTES_MAX,
        raw_bytes, raw_length_bytes, &decoded_length_bytes);
    if (status != USFX_OK) {
        usfx_render_fail(state, status, element);
        return false;
    }
    *bytes_out = attribute_scratch;
    *length_bytes_out = decoded_length_bytes;
    return true;
}

bool usfx_render_marker(usfx_render_state *state, uint32_t element,
    uint32_t blob_offset_bytes, const char **marker_bytes, uint32_t *marker_length_bytes)
{
    assert(state != NULL);
    assert(element > USFX_ELEMENT_NONE);
    assert(element < USFX_ELEMENT_COUNT);
    assert(marker_bytes != NULL);
    assert(marker_length_bytes != NULL);

    // USFM prefers style: it carries the original marker with its level suffix
    // (mt1, is1, q2). sfm is the base marker used by HTML classes.
    const char *value = NULL;
    uint32_t length_bytes = 0;
    if (usfx_render_attribute_find(state->doc, blob_offset_bytes, USFX_ATTRIBUTE_STYLE,
            &value, &length_bytes)) {
        if (usfx_render_decode_attribute(state, value, length_bytes, element, marker_bytes,
                marker_length_bytes) && *marker_length_bytes > 0) {
            return true;
        }
        return false;
    }
    if (usfx_render_attribute_find(state->doc, blob_offset_bytes, USFX_ATTRIBUTE_SFM,
            &value, &length_bytes)) {
        if (usfx_render_decode_attribute(state, value, length_bytes, element, marker_bytes,
                marker_length_bytes) && *marker_length_bytes > 0) {
            return true;
        }
        return false;
    }
    const char *name = usfx_element_name(element);
    assert(name != NULL);
    *marker_bytes = name;
    *marker_length_bytes = (uint32_t)strlen(name);
    return true;
}
