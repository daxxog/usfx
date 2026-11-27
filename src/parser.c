// parser.c — USFX XML subset tokenizer and event emitter.
//
// One forward pass, one main loop, no recursion. Nesting is tracked with an
// explicit stack of element ids rather than the C call stack, so the depth
// limit is a property of the data, not of the machine. Control flow lives in
// one place; the helpers below either consume one token or answer one question
// about a byte, and every loop is bounded by the input length.
//
// The parser never mutates the input. Text without entities is reported as a
// zero-copy span into the input; text with entities is decoded into a single
// static scratch buffer, which is why text spans are only guaranteed until the
// next event.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include "internal.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

// Static scratch for entity-bearing text runs. USFX_TEXT_BYTES_MAX is 16 KiB:
// large enough for any real paragraph, small enough to keep the library's
// static footprint uninteresting on embedded targets.
static char text_scratch[USFX_TEXT_BYTES_MAX];

// All parser state lives here so helpers can advance the cursor without
// threading a dozen parameters. The element stack stores vocabulary ids, not
// pointers, so a close tag cannot hold a dangling name span.
typedef struct parser_state {
    const char *bytes;
    uint32_t length_bytes;
    const usfx_handlers *handlers;
    uint32_t offset_bytes;
    uint32_t depth;
    uint32_t stack[USFX_DEPTH_MAX];
    usfx_attr attributes[USFX_ATTRS_MAX];
    usfx_status status;
    uint32_t error_offset_bytes;
    uint32_t error_element;
    uint32_t position_line;
    uint32_t position_line_start_bytes;
    uint32_t position_scanned_bytes;
    bool root_seen;
    bool root_closed;
} parser_state;

static usfx_status parser_fail(parser_state *state, usfx_status status,
    uint32_t offset_bytes, uint32_t element);
static bool parser_utf8_is_continuation(unsigned char byte);
static bool parser_utf8_second_ok(unsigned char first, unsigned char second);
static uint32_t parser_utf8_invalid_offset(const parser_state *state);
static uint32_t parser_current_element(const parser_state *state);
static void parser_position_event(parser_state *state, uint32_t offset_bytes);
static usfx_status parser_finish(parser_state *state, usfx_diag *diag_out);
static usfx_status parser_declaration(parser_state *state);
static usfx_status parser_markup(parser_state *state);
static usfx_status parser_processing_instruction(parser_state *state);
static usfx_status parser_bang(parser_state *state);
static usfx_status parser_comment(parser_state *state);
static usfx_status parser_cdata(parser_state *state);
static usfx_status parser_open_tag(parser_state *state);
static usfx_status parser_attributes(parser_state *state, uint32_t element, bool is_root,
    uint32_t *attr_count, bool *self_closed);
static usfx_status parser_attribute(parser_state *state, uint32_t element, bool is_root,
    uint32_t *attr_count);
static usfx_status parser_attribute_value(parser_state *state, uint32_t element,
    uint32_t *value_start_bytes, uint32_t *value_length_bytes);
static usfx_status parser_close_tag(parser_state *state);
static usfx_status parser_text(parser_state *state);
static usfx_status parser_outside_text(parser_state *state);

// Initialize every field explicitly so no parser state can be read before it
// is assigned. The position cursor starts at line 1, column 1, offset 0.
static void parser_state_init(parser_state *state, const char *bytes,
    uint32_t length_bytes, const usfx_handlers *handlers)
{
    assert(state != NULL);
    assert(handlers != NULL);
    assert(bytes != NULL || length_bytes == 0);
    state->bytes = bytes;
    state->length_bytes = length_bytes;
    state->handlers = handlers;
    state->offset_bytes = 0;
    state->depth = 0;
    state->status = USFX_OK;
    state->error_offset_bytes = 0;
    state->error_element = USFX_ELEMENT_NONE;
    state->position_line = 1;
    state->position_line_start_bytes = 0;
    state->position_scanned_bytes = 0;
    state->root_seen = false;
    state->root_closed = false;
}

// The entry point. The loop is deliberately flat: one branch per token class,
// and every helper returns either USFX_OK or the exact failure status.
usfx_status usfx_parse(const char *bytes, uint32_t length_bytes,
    const usfx_handlers *handlers, usfx_diag *diag_out)
{
    // Programmer errors crash here rather than producing silent garbage.
    assert(handlers != NULL);
    assert(bytes != NULL || length_bytes == 0);
    assert(handlers->on_element_start != NULL);
    assert(handlers->on_element_end != NULL);
    assert(handlers->on_text != NULL);
    assert(USFX_DEPTH_MAX > 0);
    assert(USFX_ATTRS_MAX > 0);

    if (diag_out != NULL) {
        *diag_out = (usfx_diag){0};
    }

    parser_state state;
    parser_state_init(&state, bytes, length_bytes, handlers);

    if (length_bytes == 0) {
        parser_fail(&state, USFX_ERR_INPUT_EMPTY, 0, USFX_ELEMENT_NONE);
        return parser_finish(&state, diag_out);
    }
    if (length_bytes > USFX_INPUT_BYTES_MAX) {
        // Check before touching any byte: the caller's buffer may be smaller
        // than the claimed length, and the claim itself is the error.
        parser_fail(&state, USFX_ERR_INPUT_TOO_LARGE, 0, USFX_ELEMENT_NONE);
        return parser_finish(&state, diag_out);
    }
    assert(length_bytes > 0);
    assert(length_bytes <= USFX_INPUT_BYTES_MAX);

    // Validate before tokenizing: a handler must never see half of a scalar,
    // and decoding entities cannot repair an ill-formed byte sequence.
    uint32_t invalid_offset_bytes = parser_utf8_invalid_offset(&state);
    assert(invalid_offset_bytes <= length_bytes);
    if (invalid_offset_bytes < length_bytes) {
        parser_fail(&state, USFX_ERR_INPUT_NOT_UTF8, invalid_offset_bytes,
            USFX_ELEMENT_NONE);
        return parser_finish(&state, diag_out);
    }

    usfx_status status = parser_declaration(&state);
    while (status == USFX_OK) {
        if (state.offset_bytes >= state.length_bytes) {
            break;
        }
        if (state.bytes[state.offset_bytes] == '<') {
            status = parser_markup(&state);
        } else if (state.depth == 0) {
            status = parser_outside_text(&state);
        } else {
            status = parser_text(&state);
        }
    }
    if (status == USFX_OK) {
        if (state.depth > 0) {
            // The input ended with elements still open.
            status = parser_fail(&state, USFX_ERR_TRUNCATED, state.length_bytes,
                parser_current_element(&state));
        } else if (!state.root_seen) {
            // A document with no root at all is not a smaller USFX document.
            status = parser_fail(&state, USFX_ERR_TRUNCATED, state.length_bytes,
                USFX_ELEMENT_NONE);
        }
    }
    return parser_finish(&state, diag_out);
}

// A continuation byte carries six payload bits but no lead information, so one
// appearing on its own can never begin a scalar.
static bool parser_utf8_is_continuation(unsigned char byte)
{
    assert(sizeof(byte) == 1);
    return byte >= 0x80u && byte <= 0xBFu;
}

// The second byte disambiguates overlong forms and surrogates. These are the
// only lead bytes whose valid continuation range is narrower than 80..BF.
static bool parser_utf8_second_ok(unsigned char first, unsigned char second)
{
    assert(first >= 0xC2u);
    assert(first <= 0xF4u);
    if (!parser_utf8_is_continuation(second)) {
        return false;
    }
    if (first == 0xE0u) {
        // E0 80..9F would re-encode an ASCII scalar in three bytes.
        return second >= 0xA0u;
    }
    if (first == 0xEDu) {
        // ED A0..BF spells a UTF-16 surrogate half, not a Unicode scalar.
        return second <= 0x9Fu;
    }
    if (first == 0xF0u) {
        // F0 80..8F would re-encode a three-byte scalar in four bytes.
        return second >= 0x90u;
    }
    if (first == 0xF4u) {
        // F4 90..BF would exceed U+10FFFF, the last Unicode scalar.
        return second <= 0x8Fu;
    }
    return true;
}

// Return the offset of the first ill-formed sequence, or length_bytes when the
// input is well-formed. The scan is linear and table-free: four lead classes
// cover every valid scalar, and a truncated sequence is reported at its lead
// byte because that is the byte a caller must fix, not the EOF where it is seen.
static uint32_t parser_utf8_invalid_offset(const parser_state *state)
{
    assert(state != NULL);
    assert(state->bytes != NULL);
    assert(state->length_bytes > 0);
    uint32_t length_bytes = state->length_bytes;
    uint32_t index = 0;
    while (index < length_bytes) {
        unsigned char first = (unsigned char)state->bytes[index];
        if (first < 0x80u) {
            index += 1;
            continue;
        }
        if (first < 0xC2u) {
            // Lone continuation or an overlong two-byte lead (C0/C1).
            return index;
        }
        if (first > 0xF4u) {
            // F5..FF can never start a UTF-8 scalar.
            return index;
        }
        uint32_t sequence_bytes = 0;
        if (first < 0xE0u) {
            sequence_bytes = 2;
        } else if (first < 0xF0u) {
            sequence_bytes = 3;
        } else {
            sequence_bytes = 4;
        }
        if (index + sequence_bytes > length_bytes) {
            return index;
        }
        if (!parser_utf8_second_ok(first, (unsigned char)state->bytes[index + 1])) {
            return index;
        }
        for (uint32_t byte_index = 2; byte_index < sequence_bytes; byte_index += 1) {
            unsigned char byte = (unsigned char)state->bytes[index + byte_index];
            if (!parser_utf8_is_continuation(byte)) {
                return index;
            }
        }
        index += sequence_bytes;
    }
    assert(index == length_bytes);
    return length_bytes;
}

// Record the failure position and its element once; later returns pass the
// status along. Computing line and column lazily keeps the hot loop free of
// per-byte bookkeeping.
static usfx_status parser_fail(parser_state *state, usfx_status status,
    uint32_t offset_bytes, uint32_t element)
{
    assert(state != NULL);
    assert(status != USFX_OK);
    assert(offset_bytes <= state->length_bytes);
    assert(element < USFX_ELEMENT_COUNT);
    assert(state->status == USFX_OK);
    state->status = status;
    state->error_offset_bytes = offset_bytes;
    state->error_element = element;
    return status;
}

static void parser_diag_fill(parser_state *state, usfx_diag *diag)
{
    assert(state != NULL);
    assert(diag != NULL);
    uint32_t offset_bytes = state->error_offset_bytes;
    assert(offset_bytes <= state->length_bytes);

    uint32_t line = 1;
    uint32_t line_start_bytes = 0;
    for (uint32_t index = 0; index < offset_bytes; index += 1) {
        if (state->bytes[index] == '\n') {
            line += 1;
            line_start_bytes = index + 1;
        }
    }
    diag->line = line;
    diag->column = offset_bytes - line_start_bytes + 1;
    diag->byte_offset = offset_bytes;
    diag->element = state->error_element;
    assert(diag->line >= 1);
    assert(diag->column >= 1);
}

static usfx_status parser_finish(parser_state *state, usfx_diag *diag_out)
{
    assert(state != NULL);
    if (state->status == USFX_OK) {
        return USFX_OK;
    }
    assert(state->status != USFX_OK);
    if (diag_out != NULL) {
        parser_diag_fill(state, diag_out);
    }
    return state->status;
}

static uint32_t parser_current_element(const parser_state *state)
{
    assert(state != NULL);
    assert(state->depth <= USFX_DEPTH_MAX);
    if (state->depth == 0) {
        return USFX_ELEMENT_NONE;
    }
    uint32_t element = state->stack[state->depth - 1];
    assert(element > USFX_ELEMENT_NONE);
    return element;
}

// Events arrive in document order, so the line cursor only moves forward: the
// total work for a whole parse is one pass over the input, even though line and
// column are computed per event. A self-closed element reports the same offset
// twice (once for its start and once for its end), which is allowed.
static void parser_position_event(parser_state *state, uint32_t offset_bytes)
{
    assert(state != NULL);
    if (state->handlers->on_event_position == NULL) {
        return;
    }
    assert(offset_bytes <= state->length_bytes);
    assert(offset_bytes >= state->position_scanned_bytes);

    uint32_t line = state->position_line;
    uint32_t line_start_bytes = state->position_line_start_bytes;
    for (uint32_t index = state->position_scanned_bytes; index < offset_bytes; index += 1) {
        if (state->bytes[index] == '\n') {
            line += 1;
            line_start_bytes = index + 1;
        }
    }
    state->position_line = line;
    state->position_line_start_bytes = line_start_bytes;
    state->position_scanned_bytes = offset_bytes;
    state->handlers->on_event_position(state->handlers->context, line,
        offset_bytes - line_start_bytes + 1, offset_bytes);
}

static bool byte_is_space(char byte)
{
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
}

static bool byte_is_ascii_letter(char byte)
{
    if (byte >= 'a' && byte <= 'z') {
        return true;
    }
    if (byte >= 'A' && byte <= 'Z') {
        return true;
    }
    return false;
}

// XML names are much broader than USFX needs. The vocabulary is ASCII, so a
// non-ASCII byte ends the name and therefore fails lookup: no silent aliasing.
static bool byte_is_name_byte(char byte)
{
    if (byte_is_ascii_letter(byte)) {
        return true;
    }
    if (byte >= '0' && byte <= '9') {
        return true;
    }
    if (byte == '_' || byte == '-' || byte == '.' || byte == ':') {
        return true;
    }
    return false;
}

static void parser_skip_space(parser_state *state)
{
    assert(state != NULL);
    assert(state->offset_bytes <= state->length_bytes);
    while (state->offset_bytes < state->length_bytes) {
        if (!byte_is_space(state->bytes[state->offset_bytes])) {
            break;
        }
        state->offset_bytes += 1;
    }
    assert(state->offset_bytes <= state->length_bytes);
}

// Return the index just past the name starting at offset_bytes. Pure: it only
// reads bytes, so callers keep ownership of the cursor.
static uint32_t parser_name_end(const char *bytes, uint32_t length_bytes,
    uint32_t offset_bytes)
{
    assert(bytes != NULL);
    assert(offset_bytes <= length_bytes);
    uint32_t cursor = offset_bytes;
    while (cursor < length_bytes) {
        if (!byte_is_name_byte(bytes[cursor])) {
            break;
        }
        cursor += 1;
    }
    assert(cursor <= length_bytes);
    assert(cursor >= offset_bytes);
    return cursor;
}

// Find sequence_bytes in [start_bytes, length_bytes). Returns length_bytes when
// absent, which is a value no real start index can take, so callers can use one
// comparison for "not found". The loop is bounded by the input length.
static uint32_t parser_find_sequence(const char *bytes, uint32_t length_bytes,
    uint32_t start_bytes, const char *sequence_bytes, uint32_t sequence_length_bytes)
{
    assert(bytes != NULL);
    assert(sequence_bytes != NULL);
    assert(sequence_length_bytes > 0);
    assert(start_bytes <= length_bytes);
    if (sequence_length_bytes > length_bytes) {
        return length_bytes;
    }
    uint32_t last_start_bytes = length_bytes - sequence_length_bytes;
    uint32_t index = start_bytes;
    while (index <= last_start_bytes) {
        if (bytes[index] == sequence_bytes[0]) {
            if (memcmp(bytes + index, sequence_bytes, sequence_length_bytes) == 0) {
                return index;
            }
        }
        index += 1;
    }
    return length_bytes;
}

// ---------------------------------------------------------------------------
// Prolog: the XML declaration and other processing instructions.
// ---------------------------------------------------------------------------

// Compare an encoding value to "utf-8" ignoring ASCII case. UTF-8 is the only
// encoding the library accepts; everything else means the caller decoded the
// bytes incorrectly before handing them over.
static bool encoding_is_utf8(const char *bytes, uint32_t length_bytes)
{
    assert(bytes != NULL);
    assert(sizeof(bytes[0]) == 1);
    if (length_bytes != 5) {
        return false;
    }
    for (uint32_t index = 0; index < 5; index += 1) {
        char byte = bytes[index];
        if (byte >= 'A' && byte <= 'Z') {
            byte = (char)(byte - 'A' + 'a');
        }
        if (byte != "utf-8"[index]) {
            return false;
        }
    }
    return true;
}

// Inspect the declaration body for an encoding pseudo-attribute. A declaration
// that mentions encoding must spell it as a well-formed attribute; silently
// ignoring a malformed one would accept bytes we cannot trust.
static usfx_status parser_declaration_encoding(parser_state *state, uint32_t start_bytes,
    uint32_t end_bytes)
{
    assert(state != NULL);
    assert(start_bytes <= end_bytes);
    assert(end_bytes <= state->length_bytes);

    uint32_t cursor = start_bytes;
    while (cursor + 8 <= end_bytes) {
        if (memcmp(state->bytes + cursor, "encoding", 8) != 0) {
            cursor += 1;
            continue;
        }
        // Only a pseudo-attribute at a token boundary counts; the word may
        // legitimately appear inside another attribute's quoted value.
        if (cursor != start_bytes && !byte_is_space(state->bytes[cursor - 1])) {
            cursor += 1;
            continue;
        }
        uint32_t position = cursor + 8;
        while (position < end_bytes && byte_is_space(state->bytes[position])) {
            position += 1;
        }
        if (position >= end_bytes) {
            return parser_fail(state, USFX_ERR_BAD_DECL, cursor, USFX_ELEMENT_NONE);
        }
        if (state->bytes[position] != '=') {
            return parser_fail(state, USFX_ERR_BAD_DECL, position, USFX_ELEMENT_NONE);
        }
        position += 1;
        while (position < end_bytes && byte_is_space(state->bytes[position])) {
            position += 1;
        }
        if (position >= end_bytes) {
            return parser_fail(state, USFX_ERR_BAD_DECL, position, USFX_ELEMENT_NONE);
        }
        char quote = state->bytes[position];
        if (quote != '"' && quote != '\'') {
            return parser_fail(state, USFX_ERR_BAD_DECL, position, USFX_ELEMENT_NONE);
        }
        position += 1;
        uint32_t value_start_bytes = position;
        while (position < end_bytes && state->bytes[position] != quote) {
            position += 1;
        }
        if (position >= end_bytes) {
            return parser_fail(state, USFX_ERR_BAD_DECL, value_start_bytes,
                USFX_ELEMENT_NONE);
        }
        if (!encoding_is_utf8(state->bytes + value_start_bytes,
                position - value_start_bytes)) {
            return parser_fail(state, USFX_ERR_INPUT_NOT_UTF8, value_start_bytes,
                USFX_ELEMENT_NONE);
        }
        cursor = position + 1;
    }
    return USFX_OK;
}

// Consume an optional declaration at offset zero. Anything that merely looks
// like a declaration elsewhere is left to parser_markup, where it becomes a
// BAD_PI: XML reserves the "xml" target for the prolog.
static usfx_status parser_declaration(parser_state *state)
{
    assert(state != NULL);
    assert(state->offset_bytes == 0);
    assert(state->length_bytes > 0);

    const char *bytes = state->bytes;
    uint32_t length_bytes = state->length_bytes;
    // A UTF-8 BOM is legal before the prolog. eBible's KJV USFX carries one;
    // without this skip those three bytes look like prose before the '<'.
    uint32_t start_bytes = 0;
    if (length_bytes >= 3 && (unsigned char)bytes[0] == 0xEFu
        && (unsigned char)bytes[1] == 0xBBu
        && (unsigned char)bytes[2] == 0xBFu) {
        start_bytes = 3;
    }
    if (length_bytes < start_bytes + 5) {
        // The BOM still belongs to the prolog: leaving the cursor at zero would
        // report its bytes as prose before the document element.
        state->offset_bytes = start_bytes;
        return USFX_OK;
    }
    if (memcmp(bytes + start_bytes, "<?xml", 5) != 0) {
        state->offset_bytes = start_bytes;
        return USFX_OK;
    }
    uint32_t declaration_end = start_bytes + 5;
    if (length_bytes == declaration_end) {
        return parser_fail(state, USFX_ERR_TRUNCATED, length_bytes, USFX_ELEMENT_NONE);
    }
    char after = bytes[declaration_end];
    if (!byte_is_space(after)) {
        if (after != '?') {
            // "<?xmlfoo?>" is a processing instruction with a reserved target,
            // not a declaration; markup dispatch rejects it as BAD_PI.
            state->offset_bytes = start_bytes;
            return USFX_OK;
        }
    }
    uint32_t close_bytes = parser_find_sequence(bytes, length_bytes,
        declaration_end, "?>", 2);
    if (close_bytes == length_bytes) {
        return parser_fail(state, USFX_ERR_TRUNCATED, length_bytes, USFX_ELEMENT_NONE);
    }
    usfx_status status = parser_declaration_encoding(state, declaration_end,
        close_bytes);
    if (status != USFX_OK) {
        return status;
    }
    state->offset_bytes = close_bytes + 2;
    return USFX_OK;
}

static usfx_status parser_processing_instruction(parser_state *state)
{
    assert(state != NULL);
    assert(state->offset_bytes + 1 < state->length_bytes);
    assert(state->bytes[state->offset_bytes] == '<');
    assert(state->bytes[state->offset_bytes + 1] == '?');

    uint32_t close_bytes = parser_find_sequence(state->bytes, state->length_bytes,
        state->offset_bytes + 2, "?>", 2);
    if (close_bytes == state->length_bytes) {
        return parser_fail(state, USFX_ERR_TRUNCATED, state->length_bytes,
            parser_current_element(state));
    }
    return parser_fail(state, USFX_ERR_BAD_PI, state->offset_bytes,
        parser_current_element(state));
}

// ---------------------------------------------------------------------------
// Markup dispatch: '<' has been seen.
// ---------------------------------------------------------------------------

static usfx_status parser_markup(parser_state *state)
{
    assert(state != NULL);
    assert(state->offset_bytes < state->length_bytes);
    assert(state->bytes[state->offset_bytes] == '<');
    if (state->offset_bytes + 1 >= state->length_bytes) {
        return parser_fail(state, USFX_ERR_TRUNCATED, state->length_bytes,
            parser_current_element(state));
    }
    char next = state->bytes[state->offset_bytes + 1];
    switch (next) {
    case '?':
        return parser_processing_instruction(state);
    case '!':
        return parser_bang(state);
    case '/':
        return parser_close_tag(state);
    default:
        if (byte_is_ascii_letter(next)) {
            return parser_open_tag(state);
        }
        // A '<' that starts neither a tag, a comment, nor a declaration is
        // prose that forgot to escape its less-than sign.
        return parser_fail(state, USFX_ERR_BAD_TEXT, state->offset_bytes,
            parser_current_element(state));
    }
}

static usfx_status parser_bang(parser_state *state)
{
    assert(state != NULL);
    assert(state->offset_bytes + 1 < state->length_bytes);
    assert(state->bytes[state->offset_bytes + 1] == '!');
    if (state->offset_bytes + 2 >= state->length_bytes) {
        return parser_fail(state, USFX_ERR_TRUNCATED, state->length_bytes,
            parser_current_element(state));
    }
    char marker = state->bytes[state->offset_bytes + 2];
    if (marker == '-') {
        return parser_comment(state);
    }
    if (marker == '[') {
        return parser_cdata(state);
    }
    if (marker == 'D') {
        uint32_t remaining_bytes = state->length_bytes - state->offset_bytes;
        if (remaining_bytes >= 9) {
            if (memcmp(state->bytes + state->offset_bytes + 2, "DOCTYPE", 7) == 0) {
                return parser_fail(state, USFX_ERR_BAD_DOCTYPE, state->offset_bytes,
                    parser_current_element(state));
            }
        }
    }
    // <!ELEMENT, <!ENTITY, and friends are equally outside the subset.
    return parser_fail(state, USFX_ERR_BAD_TAG, state->offset_bytes,
        parser_current_element(state));
}

static usfx_status parser_comment(parser_state *state)
{
    assert(state != NULL);
    assert(state->bytes[state->offset_bytes] == '<');
    assert(state->offset_bytes + 2 < state->length_bytes);

    uint32_t opener_bytes = state->offset_bytes + 4;
    if (state->length_bytes - state->offset_bytes < 4) {
        return parser_fail(state, USFX_ERR_TRUNCATED, state->length_bytes,
            parser_current_element(state));
    }
    if (state->bytes[state->offset_bytes + 2] != '-'
        || state->bytes[state->offset_bytes + 3] != '-') {
        return parser_fail(state, USFX_ERR_BAD_TAG, state->offset_bytes,
            parser_current_element(state));
    }
    uint32_t close_bytes = parser_find_sequence(state->bytes, state->length_bytes,
        opener_bytes, "-->", 3);
    if (close_bytes == state->length_bytes) {
        return parser_fail(state, USFX_ERR_BAD_COMMENT, state->offset_bytes,
            parser_current_element(state));
    }
    parser_position_event(state, state->offset_bytes);
    if (state->handlers->on_comment != NULL) {
        state->handlers->on_comment(state->handlers->context,
            state->bytes + opener_bytes, close_bytes - opener_bytes);
    }
    state->offset_bytes = close_bytes + 3;
    return USFX_OK;
}

// CDATA is already "decoded" text: entities inside are literal, so the span is
// handed to on_text without consulting the entity decoder.
static usfx_status parser_cdata(parser_state *state)
{
    assert(state != NULL);
    assert(state->bytes[state->offset_bytes] == '<');
    assert(state->offset_bytes + 2 < state->length_bytes);

    // Text at depth zero is outside the document element; CDATA is still text.
    if (state->depth == 0) {
        return parser_fail(state, USFX_ERR_BAD_TEXT, state->offset_bytes,
            USFX_ELEMENT_NONE);
    }
    if (state->length_bytes - state->offset_bytes < 9) {
        return parser_fail(state, USFX_ERR_TRUNCATED, state->length_bytes,
            parser_current_element(state));
    }
    if (memcmp(state->bytes + state->offset_bytes, "<![CDATA[", 9) != 0) {
        return parser_fail(state, USFX_ERR_BAD_TAG, state->offset_bytes,
            parser_current_element(state));
    }
    uint32_t content_bytes = state->offset_bytes + 9;
    uint32_t close_bytes = parser_find_sequence(state->bytes, state->length_bytes,
        content_bytes, "]]>", 3);
    if (close_bytes == state->length_bytes) {
        return parser_fail(state, USFX_ERR_BAD_CDATA, state->offset_bytes,
            parser_current_element(state));
    }
    parser_position_event(state, content_bytes);
    state->handlers->on_text(state->handlers->context, state->bytes + content_bytes,
        close_bytes - content_bytes);
    state->offset_bytes = close_bytes + 3;
    return USFX_OK;
}

// ---------------------------------------------------------------------------
// Elements.
// ---------------------------------------------------------------------------

// Namespace declarations and schema-location attributes are only meaningful on
// the document element; the schema puts them there and nowhere else. They are
// matched by prefix because their values are IRIs the vocabulary cannot own.
static bool attribute_name_is_namespace(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    if (name_length == 5 && memcmp(name_bytes, "xmlns", 5) == 0) {
        return true;
    }
    if (name_length > 6 && memcmp(name_bytes, "xmlns:", 6) == 0) {
        return true;
    }
    if (name_length > 4 && memcmp(name_bytes, "xsi:", 4) == 0) {
        return true;
    }
    return false;
}

static usfx_status parser_open_tag(parser_state *state)
{
    assert(state != NULL);
    assert(state->bytes[state->offset_bytes] == '<');
    assert(state->offset_bytes + 1 < state->length_bytes);
    uint32_t tag_offset_bytes = state->offset_bytes;

    uint32_t name_start_bytes = state->offset_bytes + 1;
    uint32_t name_end_bytes = parser_name_end(state->bytes, state->length_bytes,
        name_start_bytes);
    uint32_t name_length = name_end_bytes - name_start_bytes;
    assert(name_length > 0);
    for (uint32_t index = name_start_bytes; index < name_end_bytes; index += 1) {
        if (state->bytes[index] == ':') {
            return parser_fail(state, USFX_ERR_BAD_TAG, index, USFX_ELEMENT_NONE);
        }
    }
    if (name_length > USFX_NAME_BYTES_MAX) {
        return parser_fail(state, USFX_ERR_UNKNOWN_ELEMENT, name_start_bytes,
            USFX_ELEMENT_NONE);
    }
    uint32_t element = usfx_element_lookup(state->bytes + name_start_bytes, name_length);
    if (element == USFX_ELEMENT_NONE) {
        return parser_fail(state, USFX_ERR_UNKNOWN_ELEMENT, name_start_bytes,
            USFX_ELEMENT_NONE);
    }
    if (state->depth == USFX_DEPTH_MAX) {
        return parser_fail(state, USFX_ERR_DEPTH, name_start_bytes, element);
    }
    if (state->depth == 0 && state->root_closed) {
        return parser_fail(state, USFX_ERR_NESTING, name_start_bytes, element);
    }

    state->offset_bytes = name_end_bytes;
    bool is_root = state->depth == 0;
    bool self_closed = false;
    uint32_t attr_count = 0;
    usfx_status status = parser_attributes(state, element, is_root, &attr_count,
        &self_closed);
    if (status != USFX_OK) {
        return status;
    }

    assert(state->depth < USFX_DEPTH_MAX);
    state->stack[state->depth] = element;
    state->depth += 1;
    state->root_seen = true;
    parser_position_event(state, tag_offset_bytes);
    state->handlers->on_element_start(state->handlers->context, element,
        state->attributes, attr_count);
    if (self_closed) {
        state->depth -= 1;
        parser_position_event(state, tag_offset_bytes);
        state->handlers->on_element_end(state->handlers->context, element);
        if (state->depth == 0) {
            state->root_closed = true;
        }
    }
    return USFX_OK;
}

// Consume attributes and the closing '>' or '/>' of an open tag. Every
// iteration eats at least one byte (parser_attribute guarantees it), so the
// loop cannot spin even on a malformed document.
static usfx_status parser_attributes(parser_state *state, uint32_t element, bool is_root,
    uint32_t *attr_count, bool *self_closed)
{
    assert(state != NULL);
    assert(attr_count != NULL);
    assert(self_closed != NULL);
    assert(*attr_count == 0);
    *self_closed = false;
    for (;;) {
        parser_skip_space(state);
        if (state->offset_bytes >= state->length_bytes) {
            return parser_fail(state, USFX_ERR_TRUNCATED, state->length_bytes, element);
        }
        char byte = state->bytes[state->offset_bytes];
        if (byte == '>') {
            state->offset_bytes += 1;
            return USFX_OK;
        }
        if (byte == '/') {
            if (state->offset_bytes + 1 >= state->length_bytes) {
                return parser_fail(state, USFX_ERR_TRUNCATED, state->length_bytes, element);
            }
            if (state->bytes[state->offset_bytes + 1] != '>') {
                return parser_fail(state, USFX_ERR_BAD_TAG, state->offset_bytes, element);
            }
            state->offset_bytes += 2;
            *self_closed = true;
            return USFX_OK;
        }
        uint32_t before_bytes = state->offset_bytes;
        usfx_status status = parser_attribute(state, element, is_root, attr_count);
        if (status != USFX_OK) {
            return status;
        }
        // NDEBUG compiles the assert away; the cast keeps -Werror happy there.
        assert(state->offset_bytes > before_bytes);
        (void)before_bytes;
    }
}

// Parse "= \"value\"" after the attribute name. The value is returned as a raw
// span: entity decoding is the caller's job, per the public contract.
static usfx_status parser_attribute_value(parser_state *state, uint32_t element,
    uint32_t *value_start_bytes, uint32_t *value_length_bytes)
{
    assert(state != NULL);
    assert(value_start_bytes != NULL);
    assert(value_length_bytes != NULL);
    assert(state->offset_bytes <= state->length_bytes);

    parser_skip_space(state);
    if (state->offset_bytes >= state->length_bytes) {
        return parser_fail(state, USFX_ERR_TRUNCATED, state->length_bytes, element);
    }
    if (state->bytes[state->offset_bytes] != '=') {
        // Valueless attributes are SGML, not XML. Fail rather than guess.
        return parser_fail(state, USFX_ERR_BAD_ATTR, state->offset_bytes, element);
    }
    state->offset_bytes += 1;
    parser_skip_space(state);
    if (state->offset_bytes >= state->length_bytes) {
        return parser_fail(state, USFX_ERR_TRUNCATED, state->length_bytes, element);
    }
    char quote = state->bytes[state->offset_bytes];
    if (quote != '"' && quote != '\'') {
        return parser_fail(state, USFX_ERR_BAD_ATTR, state->offset_bytes, element);
    }
    state->offset_bytes += 1;
    uint32_t start_bytes = state->offset_bytes;
    while (state->offset_bytes < state->length_bytes) {
        if (state->bytes[state->offset_bytes] == quote) {
            break;
        }
        state->offset_bytes += 1;
    }
    if (state->offset_bytes >= state->length_bytes) {
        return parser_fail(state, USFX_ERR_TRUNCATED, state->length_bytes, element);
    }
    *value_start_bytes = start_bytes;
    *value_length_bytes = state->offset_bytes - start_bytes;
    state->offset_bytes += 1;
    assert(state->offset_bytes <= state->length_bytes);
    return USFX_OK;
}

static usfx_status parser_attribute(parser_state *state, uint32_t element, bool is_root,
    uint32_t *attr_count)
{
    assert(state != NULL);
    assert(attr_count != NULL);
    assert(*attr_count <= USFX_ATTRS_MAX);
    assert(state->offset_bytes < state->length_bytes);

    uint32_t name_start_bytes = state->offset_bytes;
    uint32_t name_end_bytes = parser_name_end(state->bytes, state->length_bytes,
        name_start_bytes);
    uint32_t name_length = name_end_bytes - name_start_bytes;
    if (name_length == 0) {
        return parser_fail(state, USFX_ERR_BAD_ATTR, name_start_bytes, element);
    }
    state->offset_bytes = name_end_bytes;

    uint32_t value_start_bytes = 0;
    uint32_t value_length_bytes = 0;
    usfx_status value_status = parser_attribute_value(state, element, &value_start_bytes,
        &value_length_bytes);
    if (value_status != USFX_OK) {
        return value_status;
    }

    if (is_root) {
        if (attribute_name_is_namespace(state->bytes + name_start_bytes, name_length)) {
            return USFX_OK;
        }
    }
    if (name_length > USFX_NAME_BYTES_MAX) {
        return parser_fail(state, USFX_ERR_UNKNOWN_ATTRIBUTE, name_start_bytes, element);
    }
    uint32_t attribute = usfx_attribute_lookup(state->bytes + name_start_bytes, name_length);
    if (attribute == USFX_ATTRIBUTE_NONE) {
        return parser_fail(state, USFX_ERR_UNKNOWN_ATTRIBUTE, name_start_bytes, element);
    }
    for (uint32_t index = 0; index < *attr_count; index += 1) {
        if (state->attributes[index].name == attribute) {
            return parser_fail(state, USFX_ERR_ATTR_DUPLICATE, name_start_bytes, element);
        }
    }
    if (*attr_count == USFX_ATTRS_MAX) {
        return parser_fail(state, USFX_ERR_ATTR_OVERFLOW, name_start_bytes, element);
    }
    assert(*attr_count < USFX_ATTRS_MAX);
    state->attributes[*attr_count].name = attribute;
    state->attributes[*attr_count].value_bytes = state->bytes + value_start_bytes;
    state->attributes[*attr_count].value_length_bytes = value_length_bytes;
    *attr_count += 1;
    return USFX_OK;
}

static usfx_status parser_close_tag(parser_state *state)
{
    assert(state != NULL);
    assert(state->offset_bytes + 1 < state->length_bytes);
    assert(state->bytes[state->offset_bytes] == '<');
    assert(state->bytes[state->offset_bytes + 1] == '/');
    uint32_t tag_offset_bytes = state->offset_bytes;

    uint32_t name_start_bytes = state->offset_bytes + 2;
    uint32_t name_end_bytes = parser_name_end(state->bytes, state->length_bytes,
        name_start_bytes);
    uint32_t name_length = name_end_bytes - name_start_bytes;
    if (name_length == 0) {
        return parser_fail(state, USFX_ERR_BAD_TAG, name_start_bytes,
            parser_current_element(state));
    }
    for (uint32_t index = name_start_bytes; index < name_end_bytes; index += 1) {
        if (state->bytes[index] == ':') {
            return parser_fail(state, USFX_ERR_BAD_TAG, index, parser_current_element(state));
        }
    }
    state->offset_bytes = name_end_bytes;
    parser_skip_space(state);
    if (state->offset_bytes >= state->length_bytes) {
        return parser_fail(state, USFX_ERR_TRUNCATED, state->length_bytes,
            parser_current_element(state));
    }
    if (state->bytes[state->offset_bytes] != '>') {
        return parser_fail(state, USFX_ERR_BAD_TAG, state->offset_bytes,
            parser_current_element(state));
    }
    state->offset_bytes += 1;

    if (name_length > USFX_NAME_BYTES_MAX) {
        return parser_fail(state, USFX_ERR_UNKNOWN_ELEMENT, name_start_bytes,
            USFX_ELEMENT_NONE);
    }
    uint32_t element = usfx_element_lookup(state->bytes + name_start_bytes, name_length);
    if (element == USFX_ELEMENT_NONE) {
        return parser_fail(state, USFX_ERR_UNKNOWN_ELEMENT, name_start_bytes,
            USFX_ELEMENT_NONE);
    }
    if (state->depth == 0) {
        return parser_fail(state, USFX_ERR_NESTING, name_start_bytes, USFX_ELEMENT_NONE);
    }
    uint32_t open_element = state->stack[state->depth - 1];
    if (open_element != element) {
        return parser_fail(state, USFX_ERR_NESTING, name_start_bytes, open_element);
    }
    state->depth -= 1;
    parser_position_event(state, tag_offset_bytes);
    state->handlers->on_element_end(state->handlers->context, element);
    if (state->depth == 0) {
        state->root_closed = true;
    }
    return USFX_OK;
}

// ---------------------------------------------------------------------------
// Character data.
// ---------------------------------------------------------------------------

// Text inside an element: a maximal run up to the next '<'. A run with no '&'
// is handed out zero-copy; only entity-bearing runs pay for scratch.
static usfx_status parser_text(parser_state *state)
{
    assert(state != NULL);
    assert(state->depth > 0);
    assert(state->offset_bytes < state->length_bytes);

    uint32_t run_start_bytes = state->offset_bytes;
    const char *tag = memchr(state->bytes + run_start_bytes, '<',
        state->length_bytes - run_start_bytes);
    uint32_t run_end_bytes = state->length_bytes;
    if (tag != NULL) {
        run_end_bytes = (uint32_t)(tag - state->bytes);
    }
    assert(run_end_bytes >= run_start_bytes);

    // "]]>" outside CDATA is prose that forgot to end a CDATA section.
    uint32_t bracket_bytes = run_start_bytes;
    while (bracket_bytes < run_end_bytes) {
        const char *bracket = memchr(state->bytes + bracket_bytes, ']',
            run_end_bytes - bracket_bytes);
        if (bracket == NULL) {
            break;
        }
        bracket_bytes = (uint32_t)(bracket - state->bytes);
        if (run_end_bytes - bracket_bytes >= 3) {
            if (state->bytes[bracket_bytes + 1] == ']'
                && state->bytes[bracket_bytes + 2] == '>') {
                return parser_fail(state, USFX_ERR_BAD_TEXT, bracket_bytes,
                    parser_current_element(state));
            }
        }
        bracket_bytes += 1;
    }

    uint32_t run_length_bytes = run_end_bytes - run_start_bytes;
    if (run_length_bytes > 0) {
        const char *ampersand = memchr(state->bytes + run_start_bytes, '&',
            run_length_bytes);
        if (ampersand == NULL) {
            parser_position_event(state, run_start_bytes);
            state->handlers->on_text(state->handlers->context,
                state->bytes + run_start_bytes, run_length_bytes);
        } else {
            uint32_t decoded_length_bytes = 0;
            uint32_t error_offset_bytes = run_start_bytes;
            usfx_status status = usfx_entity_decode_into(text_scratch,
                USFX_TEXT_BYTES_MAX, state->bytes + run_start_bytes, run_length_bytes,
                &decoded_length_bytes, &error_offset_bytes);
            if (status != USFX_OK) {
                // The decoder reports offsets relative to the run it was given;
                // diagnostics are document-wide, so rebase before reporting.
                assert(error_offset_bytes <= run_length_bytes);
                return parser_fail(state, status, run_start_bytes + error_offset_bytes,
                    parser_current_element(state));
            }
            parser_position_event(state, run_start_bytes);
            state->handlers->on_text(state->handlers->context, text_scratch,
                decoded_length_bytes);
        }
    }
    state->offset_bytes = run_end_bytes;
    return USFX_OK;
}

// Outside the document element only whitespace is legal character data. It is
// not reported as text because no element is open to own it.
static usfx_status parser_outside_text(parser_state *state)
{
    assert(state != NULL);
    assert(state->depth == 0);
    assert(state->offset_bytes <= state->length_bytes);
    while (state->offset_bytes < state->length_bytes) {
        char byte = state->bytes[state->offset_bytes];
        if (byte == '<') {
            break;
        }
        if (!byte_is_space(byte)) {
            return parser_fail(state, USFX_ERR_BAD_TEXT, state->offset_bytes,
                USFX_ELEMENT_NONE);
        }
        state->offset_bytes += 1;
    }
    return USFX_OK;
}
