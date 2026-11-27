// search.c — scripture-text search over the compiled record stream.
//
// This is a second listener over the M2 stream, in the same style as the M3
// renderers: no input access, no recursion, and an explicit ignore depth for
// note/annotation subtrees. The only state beyond the caller's hit array is one
// fixed 16 KiB verse buffer, because a phrase may span many text runs (and
// source line breaks) inside a verse. The measured WEB maximum is 4,250 bytes;
// the buffer is deliberately four times that and overflow is explicit. Strong's
// queries reuse the same walk but read <w s="..."> attributes; that mode emits
// one hit per verse and marks the first non-empty tagged word.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include "internal.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

typedef struct search_state {
    const usfx_doc *doc;
    const char *query_bytes;
    uint32_t query_length_bytes;
    usfx_search_hit *hits;
    uint32_t hits_capacity;
    uint32_t hit_count;
    uint32_t truncated;
    usfx_status status;
    uint32_t error_record_offset;
    uint32_t error_element;
    uint32_t depth;
    bool ignore_stack[USFX_DEPTH_MAX];
    // Parallel flags for every open w, so an ignored nested w cannot close the
    // outer flagged word. The dimension is the same fixed walk depth.
    bool strong_word_stack[USFX_DEPTH_MAX];
    uint32_t ignore_depth;
    bool in_verse;
    uint32_t verse_book_index;
    uint32_t verse_chapter_index;
    uint32_t verse_number;
    uint32_t verse_record_offset;
    uint32_t book_cursor;
    uint32_t verse_cursor;
    uint32_t current_book;
    uint32_t current_chapter;
    bool chapter_seen;
    char verse_bytes[USFX_SEARCH_VERSE_BYTES_MAX];
    uint32_t verse_length_bytes;

    // Strong's mode is a second, tag-based predicate. One verse contributes one
    // hit, so only the first tagged range needs storage; the depth handles the
    // rare nested/adjacent w case without a growable queue.
    bool strong_mode;
    char strong_prefix;
    uint32_t strong_number;
    bool strong_active;
    uint32_t strong_depth;
    bool strong_started;
    uint32_t strong_start;
    uint32_t strong_end;
    bool strong_hit_set;
    uint32_t strong_hit_start;
    uint32_t strong_hit_end;
} search_state;

static char search_fold(char byte)
{
    if (byte >= 'A' && byte <= 'Z') {
        return (char)(byte - 'A' + 'a');
    }
    return byte;
}

static bool search_is_space(char byte)
{
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
}

bool usfx_search_is_strong_shape(const char *bytes, uint32_t length_bytes)
{
    assert(bytes != NULL || length_bytes == 0);
    if (length_bytes < 2) {
        return false;
    }
    char prefix = search_fold(bytes[0]);
    if (prefix != 'h' && prefix != 'g') {
        return false;
    }
    for (uint32_t index = 1; index < length_bytes; index += 1) {
        if (bytes[index] < '0' || bytes[index] > '9') {
            return false;
        }
    }
    return true;
}

static bool search_parse_strong_code(const char *bytes, uint32_t length_bytes,
    char *prefix_out, uint32_t *number_out)
{
    assert(bytes != NULL || length_bytes == 0);
    assert(prefix_out != NULL);
    assert(number_out != NULL);
    if (!usfx_search_is_strong_shape(bytes, length_bytes)) {
        return false;
    }
    char prefix = search_fold(bytes[0]);
    uint32_t number = 0;
    for (uint32_t index = 1; index < length_bytes; index += 1) {
        uint32_t digit = (uint32_t)(bytes[index] - '0');
        if (number > (UINT32_MAX - digit) / 10) {
            return false;
        }
        number = number * 10 + digit;
    }
    *prefix_out = prefix;
    *number_out = number;
    return true;
}

static bool search_strong_attribute_matches(const search_state *state,
    const char *value_bytes, uint32_t value_length_bytes)
{
    assert(state != NULL);
    assert(state->strong_mode);
    char prefix = 0;
    uint32_t number = 0;
    if (!search_parse_strong_code(value_bytes, value_length_bytes, &prefix,
            &number)) {
        return false;
    }
    return prefix == state->strong_prefix && number == state->strong_number;
}

static void search_reset_strong_verse(search_state *state)
{
    assert(state != NULL);
    assert(state->strong_depth == 0);
    state->strong_active = false;
    state->strong_depth = 0;
    state->strong_started = false;
    state->strong_start = 0;
    state->strong_end = 0;
    state->strong_hit_set = false;
    state->strong_hit_start = 0;
    state->strong_hit_end = 0;
}

static void search_flush_strong_word(search_state *state)
{
    assert(state != NULL);
    assert(state->strong_active);
    assert(state->strong_depth == 0);
    if (state->strong_started && state->strong_end > state->strong_start
        && !state->strong_hit_set) {
        state->strong_hit_set = true;
        state->strong_hit_start = state->strong_start;
        state->strong_hit_end = state->strong_end;
    }
    state->strong_active = false;
    state->strong_started = false;
    state->strong_start = 0;
    state->strong_end = 0;
}

static bool search_is_ignored_element(uint32_t element)
{
    switch (element) {
    case USFX_ELEMENT_F:
    case USFX_ELEMENT_EF:
    case USFX_ELEMENT_X:
    case USFX_ELEMENT_EX:
    case USFX_ELEMENT_REM:
    case USFX_ELEMENT_IDE:
    case USFX_ELEMENT_USFM:
    case USFX_ELEMENT_NDX:
    case USFX_ELEMENT_SECTIONBOUNDARY:
    case USFX_ELEMENT_GENERATED:
    case USFX_ELEMENT_TOC:
    case USFX_ELEMENT_TOCA:
    case USFX_ELEMENT_LANGUAGECODE:
    case USFX_ELEMENT_ID:
    case USFX_ELEMENT_H:
    case USFX_ELEMENT_CL:
    case USFX_ELEMENT_CATALOG:
    case USFX_ELEMENT_DESCRIPTION:
    case USFX_ELEMENT_SIZE:
    case USFX_ELEMENT_LOCATION:
    case USFX_ELEMENT_COPYRIGHT:
    case USFX_ELEMENT_REFERENCE:
    case USFX_ELEMENT_CAPTION:
    case USFX_ELEMENT_PERIPH:
    case USFX_ELEMENT_SIDEBAR:
    case USFX_ELEMENT_FIG:
        return true;
    default:
        return false;
    }
}

static void search_fail(search_state *state, usfx_status status, uint32_t record_offset,
    uint32_t element)
{
    assert(state != NULL);
    assert(status != USFX_OK);
    assert(state->status == USFX_OK);
    state->status = status;
    state->error_record_offset = record_offset;
    state->error_element = element;
}

// Append decoded text to the verse buffer, collapsing whitespace runs. Leading
// whitespace is dropped; trailing whitespace is trimmed at finalization.
static void search_append_text(search_state *state, const char *bytes,
    uint32_t length_bytes)
{
    assert(state != NULL);
    assert(bytes != NULL || length_bytes == 0);
    if (state->status != USFX_OK || !state->in_verse || state->ignore_depth > 0) {
        return;
    }
    for (uint32_t index = 0; index < length_bytes; index += 1) {
        char byte = bytes[index];
        if (search_is_space(byte)) {
            if (state->verse_length_bytes > 0
                && state->verse_bytes[state->verse_length_bytes - 1] != ' ') {
                if (state->verse_length_bytes == USFX_SEARCH_VERSE_BYTES_MAX) {
                    search_fail(state, USFX_ERR_SEARCH_VERSE_OVERFLOW,
                        state->verse_record_offset, USFX_ELEMENT_V);
                    return;
                }
                state->verse_bytes[state->verse_length_bytes] = ' ';
                state->verse_length_bytes += 1;
            }
            continue;
        }
        if (state->verse_length_bytes == USFX_SEARCH_VERSE_BYTES_MAX) {
            search_fail(state, USFX_ERR_SEARCH_VERSE_OVERFLOW,
                state->verse_record_offset, USFX_ELEMENT_V);
            return;
        }
        if (state->strong_active) {
            if (!state->strong_started) {
                state->strong_started = true;
                state->strong_start = state->verse_length_bytes;
            }
            state->strong_end = state->verse_length_bytes + 1;
        }
        state->verse_bytes[state->verse_length_bytes] = byte;
        state->verse_length_bytes += 1;
    }
}

static uint32_t search_trim_verse(search_state *state)
{
    assert(state != NULL);
    assert(state->verse_length_bytes <= USFX_SEARCH_VERSE_BYTES_MAX);
    while (state->verse_length_bytes > 0
        && state->verse_bytes[state->verse_length_bytes - 1] == ' ') {
        state->verse_length_bytes -= 1;
    }
    return state->verse_length_bytes;
}

static bool search_matches_at(const search_state *state, uint32_t position)
{
    assert(state != NULL);
    assert(state->query_length_bytes > 0);
    assert(position + state->query_length_bytes <= state->verse_length_bytes);
    for (uint32_t index = 0; index < state->query_length_bytes; index += 1) {
        char text_byte = search_fold(state->verse_bytes[position + index]);
        char query_byte = search_fold(state->query_bytes[index]);
        if (text_byte != query_byte) {
            return false;
        }
    }
    return true;
}

static bool search_is_continuation(char byte)
{
    assert(sizeof(byte) == 1);
    return ((unsigned char)byte & 0xC0u) == 0x80u;
}

static void search_store_hit(search_state *state, uint32_t match_position,
    uint32_t match_length_bytes)
{
    assert(state != NULL);
    assert(match_length_bytes > 0);
    assert(match_position + match_length_bytes <= state->verse_length_bytes);
    uint32_t before_bytes = match_position < USFX_SEARCH_EXCERPT_BEFORE_BYTES
        ? match_position : USFX_SEARCH_EXCERPT_BEFORE_BYTES;
    uint32_t excerpt_start = match_position - before_bytes;
    while (excerpt_start < match_position
        && search_is_continuation(state->verse_bytes[excerpt_start])) {
        excerpt_start += 1;
    }
    uint32_t occupied_bytes = (match_position - excerpt_start)
        + match_length_bytes;
    uint32_t budget_bytes = occupied_bytes < USFX_SEARCH_EXCERPT_BYTES_MAX
        ? USFX_SEARCH_EXCERPT_BYTES_MAX - occupied_bytes : 0;
    uint32_t excerpt_end = match_position + match_length_bytes + budget_bytes;
    if (excerpt_end > state->verse_length_bytes) {
        excerpt_end = state->verse_length_bytes;
    }
    while (excerpt_end < state->verse_length_bytes
        && search_is_continuation(state->verse_bytes[excerpt_end])
        && excerpt_end - excerpt_start < USFX_SEARCH_EXCERPT_BYTES_MAX) {
        excerpt_end += 1;
    }
    // If the budget ran out in the middle of a code point, back up to the
    // leading byte; a search excerpt must never contain a partial UTF-8
    // sequence.
    uint32_t match_end = match_position + match_length_bytes;
    while (excerpt_end > match_end && excerpt_end < state->verse_length_bytes
        && search_is_continuation(state->verse_bytes[excerpt_end])) {
        excerpt_end -= 1;
    }

    if (state->hit_count < state->hits_capacity) {
        assert(state->hits != NULL);
        usfx_search_hit *hit = &state->hits[state->hit_count];
        hit->book_index = state->verse_book_index;
        hit->chapter_index = state->verse_chapter_index;
        hit->verse_number = state->verse_number;
        hit->excerpt_length_bytes = excerpt_end - excerpt_start;
        hit->match_offset_bytes = match_position - excerpt_start;
        hit->match_length_bytes = match_length_bytes;
        hit->flags = 0;
        if (excerpt_start > 0) {
            hit->flags |= USFX_SEARCH_HIT_LEADING_ELLIPSIS;
        }
        if (excerpt_end < state->verse_length_bytes) {
            hit->flags |= USFX_SEARCH_HIT_TRAILING_ELLIPSIS;
        }
        assert(hit->excerpt_length_bytes <= USFX_SEARCH_EXCERPT_BYTES_MAX);
        memcpy(hit->excerpt, state->verse_bytes + excerpt_start,
            hit->excerpt_length_bytes);
        state->hit_count += 1;
    } else {
        state->truncated = 1;
    }
}

static void search_finalize_verse(search_state *state)
{
    assert(state != NULL);
    assert(state->hits_capacity == 0 || state->hits != NULL);
    if (state->strong_active && state->strong_depth > 0) {
        state->strong_depth = 0;
        search_flush_strong_word(state);
    }
    uint32_t length_bytes = search_trim_verse(state);
    if (state->status == USFX_OK) {
        if (state->strong_mode) {
            // One tagged verse is one reference; keep the first tagged word's
            // range because the hit ABI exposes a single match span.
            if (state->strong_hit_set && state->strong_hit_end > state->strong_hit_start
                && state->strong_hit_end <= length_bytes) {
                search_store_hit(state, state->strong_hit_start,
                    state->strong_hit_end - state->strong_hit_start);
            }
        } else if (state->query_length_bytes > 0) {
            uint32_t position = 0;
            while (position + state->query_length_bytes <= length_bytes) {
                if (search_matches_at(state, position)) {
                    search_store_hit(state, position, state->query_length_bytes);
                    position += state->query_length_bytes;
                } else {
                    position += 1;
                }
            }
        }
    }
    search_reset_strong_verse(state);
    state->verse_length_bytes = 0;
    state->in_verse = false;
}

static void search_push_ignore(search_state *state, bool ignored)
{
    assert(state != NULL);
    assert(state->depth < USFX_DEPTH_MAX);
    state->ignore_stack[state->depth] = ignored;
    state->depth += 1;
    if (ignored) {
        state->ignore_depth += 1;
    }
}

static void search_start_word(search_state *state, uint32_t blob_offset_bytes)
{
    assert(state != NULL);
    assert(state->strong_mode);
    bool flagged = state->strong_active;
    if (!flagged) {
        const char *value = NULL;
        uint32_t value_length_bytes = 0;
        if (usfx_render_attribute_find(state->doc, blob_offset_bytes,
                USFX_ATTRIBUTE_S, &value, &value_length_bytes)
            && search_strong_attribute_matches(state, value, value_length_bytes)) {
            flagged = true;
        }
    }
    if (!flagged) {
        return;
    }
    if (!state->strong_active) {
        state->strong_active = true;
        state->strong_started = false;
        state->strong_depth = 0;
    }
    state->strong_depth += 1;
}

static void search_start_element(search_state *state, uint32_t element,
    uint32_t record_offset, uint32_t blob_offset_bytes)
{
    assert(state != NULL);
    assert(element > USFX_ELEMENT_NONE);
    if (element == USFX_ELEMENT_W) {
        bool ignored = state->ignore_depth > 0;
        bool tracked = false;
        if (!ignored && state->strong_mode && state->in_verse) {
            search_start_word(state, blob_offset_bytes);
            tracked = state->strong_active;
        }
        state->strong_word_stack[state->depth] = tracked;
        search_push_ignore(state, ignored);
        return;
    }
    if (state->ignore_depth > 0) {
        search_push_ignore(state, true);
        return;
    }
    if (element == USFX_ELEMENT_BOOK) {
        search_finalize_verse(state);
        state->current_book = state->book_cursor;
        state->book_cursor += 1;
        state->current_chapter = USFX_INDEX_NONE;
        state->chapter_seen = false;
        search_push_ignore(state, false);
        return;
    }
    if (element == USFX_ELEMENT_C || element == USFX_ELEMENT_CP) {
        search_finalize_verse(state);
        if (state->chapter_seen) {
            state->current_chapter += 1;
        } else {
            state->current_chapter = 0;
            state->chapter_seen = true;
        }
        search_push_ignore(state, false);
        return;
    }
    if (element == USFX_ELEMENT_V) {
        search_finalize_verse(state);
        assert(state->current_book != USFX_INDEX_NONE);
        assert(state->current_chapter != USFX_INDEX_NONE);
        assert(state->verse_cursor < state->doc->verse_count);
        const usfx_verse_entry *verse = &state->doc->verses[state->verse_cursor];
        assert(verse->record_offset == record_offset);
        state->verse_book_index = state->current_book;
        state->verse_chapter_index = state->current_chapter;
        state->verse_number = verse->verse;
        state->verse_record_offset = record_offset;
        state->verse_cursor += 1;
        state->in_verse = true;
        state->verse_length_bytes = 0;
        search_reset_strong_verse(state);
        search_push_ignore(state, true);
        return;
    }
    if (element == USFX_ELEMENT_VE) {
        search_finalize_verse(state);
        search_push_ignore(state, false);
        return;
    }
    if (search_is_ignored_element(element)) {
        search_push_ignore(state, true);
        return;
    }
    search_push_ignore(state, false);
}

static void search_end_element(search_state *state, uint32_t element)
{
    assert(state != NULL);
    assert(state->depth > 0);
    state->depth -= 1;
    bool ignored = state->ignore_stack[state->depth];
    if (ignored) {
        assert(state->ignore_depth > 0);
        state->ignore_depth -= 1;
    }
    if (element == USFX_ELEMENT_W) {
        bool tracked = state->strong_word_stack[state->depth];
        if (tracked) {
            assert(state->strong_active);
            assert(state->strong_depth > 0);
            state->strong_depth -= 1;
            if (state->strong_depth == 0) {
                search_flush_strong_word(state);
            }
        }
    }
    if (element == USFX_ELEMENT_BOOK || element == USFX_ELEMENT_C
        || element == USFX_ELEMENT_CP) {
        search_finalize_verse(state);
    }
}

static void search_walk(search_state *state)
{
    assert(state != NULL);
    assert(state->doc != NULL);
    for (uint32_t index = 0; index < state->doc->record_count; index += 1) {
        if (state->status != USFX_OK) {
            break;
        }
        const usfx_record *record = &state->doc->records[index];
        if (record->op == USFX_RECORD_TEXT) {
            const char *bytes = NULL;
            uint32_t length_bytes = 0;
            usfx_render_text_span(state->doc, record->payload, &bytes, &length_bytes);
            search_append_text(state, bytes, length_bytes);
        } else if (record->op == USFX_RECORD_ELEMENT_END) {
            search_end_element(state, record->payload);
        } else {
            assert(record->op >= USFX_RECORD_ELEMENT_START_MIN);
            assert(record->op <= USFX_RECORD_ELEMENT_START_MAX);
            search_start_element(state, record->op, index, record->payload);
        }
    }
    search_finalize_verse(state);
}

static uint32_t search_normalize_query(const char *query_bytes,
    uint32_t query_length_bytes, char *normalized)
{
    assert(query_bytes != NULL || query_length_bytes == 0);
    assert(normalized != NULL);
    uint32_t target_length = 0;
    for (uint32_t index = 0; index < query_length_bytes; index += 1) {
        char byte = query_bytes[index];
        if (search_is_space(byte)) {
            if (target_length > 0 && normalized[target_length - 1] != ' ') {
                normalized[target_length] = ' ';
                target_length += 1;
            }
            continue;
        }
        normalized[target_length] = byte;
        target_length += 1;
    }
    while (target_length > 0 && normalized[target_length - 1] == ' ') {
        target_length -= 1;
    }
    assert(target_length <= USFX_SEARCH_QUERY_BYTES_MAX);
    return target_length;
}

usfx_status usfx_search(const usfx_doc *doc, const char *query_bytes,
    uint32_t query_length_bytes, usfx_search_hit *hits_out,
    uint32_t hits_capacity, uint32_t *hit_count_out, uint32_t *truncated_out,
    usfx_diag *diag_out)
{
    assert(doc != NULL);
    assert(query_bytes != NULL || query_length_bytes == 0);
    assert(hits_capacity == 0 || hits_out != NULL);
    assert(hit_count_out != NULL);
    assert(truncated_out != NULL);

    *hit_count_out = 0;
    *truncated_out = 0;
    if (diag_out != NULL) {
        *diag_out = (usfx_diag){0};
    }
    if (query_length_bytes > USFX_SEARCH_QUERY_BYTES_MAX) {
        return USFX_ERR_SEARCH_QUERY_TOO_LONG;
    }
    char strong_prefix = 0;
    uint32_t strong_number = 0;
    bool strong_mode = search_parse_strong_code(query_bytes, query_length_bytes,
        &strong_prefix, &strong_number);
    char query[USFX_SEARCH_QUERY_BYTES_MAX];
    uint32_t normalized_length = 0;
    if (!strong_mode) {
        normalized_length = search_normalize_query(query_bytes, query_length_bytes,
            query);
    }
    if ((!strong_mode && normalized_length == 0) || doc->record_count == 0) {
        return USFX_OK;
    }

    search_state state;
    memset(&state, 0, sizeof(state));
    state.doc = doc;
    state.query_bytes = strong_mode ? NULL : query;
    state.query_length_bytes = strong_mode ? 0 : normalized_length;
    state.strong_mode = strong_mode;
    state.strong_prefix = strong_prefix;
    state.strong_number = strong_number;
    state.hits = hits_out;
    state.hits_capacity = hits_capacity;
    state.status = USFX_OK;
    state.current_book = USFX_INDEX_NONE;
    state.current_chapter = USFX_INDEX_NONE;
    state.verse_record_offset = 0;
    state.error_element = USFX_ELEMENT_NONE;
    search_walk(&state);

    *hit_count_out = state.hit_count;
    *truncated_out = state.truncated;
    if (state.status != USFX_OK) {
        *hit_count_out = 0;
        *truncated_out = 0;
        if (diag_out != NULL) {
            diag_out->line = 0;
            diag_out->column = 0;
            diag_out->byte_offset = state.error_record_offset;
            diag_out->element = state.error_element;
        }
        return state.status;
    }
    return USFX_OK;
}
