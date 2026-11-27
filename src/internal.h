// internal.h — declarations shared between library translation units.
//
// This is not public API. Only src/*.c may include it; the contract users see
// is src/usfx.h. Keeping the shared entity decoder in one place means the
// parser's text events and the public usfx_entity_decode can never disagree
// about what an entity is.

#ifndef USFX_INTERNAL_H
#define USFX_INTERNAL_H

#include "usfx.h"

#include <stdbool.h>

// Decode entities into target, reporting how many bytes were written. Unlike
// usfx_entity_decode, this does not assume target_capacity >= source_length:
// the parser decodes one text run at a time into a fixed scratch buffer, and a
// run can be longer than that buffer while still fitting after decoding. When
// the output does not fit, USFX_ERR_TEXT_OVERFLOW is returned. On any error
// *decoded_length_bytes is untouched and, when error_offset_bytes is non-NULL,
// it receives the source offset of the construct that failed.
usfx_status usfx_entity_decode_into(char *target, uint32_t target_capacity,
    const char *source_bytes, uint32_t source_length_bytes,
    uint32_t *decoded_length_bytes, uint32_t *error_offset_bytes);

// ---------------------------------------------------------------------------
// M3 renderer common state and helpers.
// ---------------------------------------------------------------------------

// A bounded output writer plus the position of the current record. The two
// renderers embed this as their first field; the common helpers only ever touch
// doc/pool, never the original input.
typedef struct usfx_render_state {
    const usfx_doc *doc;
    char *out_bytes;
    uint32_t out_capacity_bytes;
    uint32_t out_length_bytes;
    usfx_status status;
    usfx_status overflow_status; // HTML or USFM overflow, chosen by the caller
    usfx_diag *diag_out;
    uint32_t record_index;
    uint32_t current_element;
    uint32_t error_record_index;
    uint32_t error_element;
} usfx_render_state;

void usfx_render_state_init(usfx_render_state *state, const usfx_doc *doc,
    char *out_buffer, uint32_t out_capacity_bytes, usfx_status overflow_status,
    usfx_diag *diag_out);

void usfx_render_fail(usfx_render_state *state, usfx_status status, uint32_t element);

usfx_status usfx_render_finish(usfx_render_state *state, uint32_t *length_bytes_out);

void usfx_render_put_bytes(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes);
void usfx_render_put_decimal(usfx_render_state *state, uint32_t value);
void usfx_render_put_html_text(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes);
// Lexicon definition text: escaped like HTML text, except context-anchored
// Strong's numbers become same-language cross-reference anchors.
void usfx_render_put_lexicon_text(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes, bool hebrew);
void usfx_render_put_html_attribute(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes);
void usfx_render_put_html_class(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes);
void usfx_render_put_usfm_text(usfx_render_state *state, const char *bytes,
    uint32_t length_bytes);
bool usfx_render_put_usfm_attribute_value(usfx_render_state *state,
    const char *bytes, uint32_t length_bytes, uint32_t element);

// ---------------------------------------------------------------------------
// M5 — shared Strong's shape predicate.
// ---------------------------------------------------------------------------

// Shape only: H or G (either case) followed by at least one decimal digit.
// Numeric range and overflow are the caller's business — routing only needs the
// shape, search additionally parses the number, and the result composer uses
// the shape before attempting a lexicon lookup. One definition keeps all three
// from drifting apart on what counts as a Strong's query.
bool usfx_search_is_strong_shape(const char *bytes, uint32_t length_bytes);

uint32_t usfx_render_pool_u32(const usfx_doc *doc, uint32_t offset_bytes);
void usfx_render_text_span(const usfx_doc *doc, uint32_t offset_bytes,
    const char **bytes_out, uint32_t *length_bytes_out);
uint32_t usfx_render_attribute_count(const usfx_doc *doc, uint32_t blob_offset_bytes);
bool usfx_render_attribute_at(const usfx_doc *doc, uint32_t blob_offset_bytes,
    uint32_t attribute_index, uint32_t *name_out, const char **value_bytes_out,
    uint32_t *value_length_bytes_out);
bool usfx_render_attribute_find(const usfx_doc *doc, uint32_t blob_offset_bytes,
    uint32_t name, const char **value_bytes_out, uint32_t *value_length_bytes_out);
bool usfx_render_decode_attribute(usfx_render_state *state, const char *raw_bytes,
    uint32_t raw_length_bytes, uint32_t element, const char **bytes_out,
    uint32_t *length_bytes_out);
bool usfx_render_marker(usfx_render_state *state, uint32_t element,
    uint32_t blob_offset_bytes, const char **marker_bytes, uint32_t *marker_length_bytes);

#endif // USFX_INTERNAL_H
