// render_search.c — C-owned fragments for the M5 study page.
//
// The page inserts these strings and delegates clicks; it never decides which
// book is selected, what a hit says, or where a neighbour is. Keeping the
// fragments here also keeps every user-visible byte inside the same escaping
// and overflow rules as the M3 renderers.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include "internal.h"
#include "lexicon.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define UI_PUT(state, literal) \
    usfx_render_put_bytes((state), (literal), (uint32_t)(sizeof(literal) - 1))

static const char ui_ellipsis[] = "\xE2\x80\xA6";
static const char ui_arrow_prev[] = "\xE2\x86\x90"; // U+2190 leftwards arrow
static const char ui_arrow_next[] = "\xE2\x86\x92"; // U+2192 rightwards arrow

static void ui_put_book_code(usfx_render_state *state, const usfx_doc *doc,
    uint32_t book_index)
{
    assert(state != NULL);
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    const usfx_book_entry *book = &doc->books[book_index];
    assert(book->code_offset_bytes < doc->pool_length_bytes);
    assert(book->code_length_bytes
        <= doc->pool_length_bytes - book->code_offset_bytes);
    const char *code = doc->pool + book->code_offset_bytes;
    usfx_render_put_html_text(state, code, book->code_length_bytes);
}

static void ui_put_reference(usfx_render_state *state, const usfx_doc *doc,
    const usfx_search_hit *hit)
{
    assert(state != NULL);
    assert(doc != NULL);
    assert(hit != NULL);
    assert(hit->book_index < doc->book_count);
    assert(hit->chapter_index
        < doc->books[hit->book_index].chapter_count);
    const uint32_t chapter_offset = doc->books[hit->book_index].chapter_first
        + hit->chapter_index;
    assert(chapter_offset < doc->chapter_count);
    ui_put_book_code(state, doc, hit->book_index);
    UI_PUT(state, " ");
    usfx_render_put_decimal(state, doc->chapters[chapter_offset].number);
    UI_PUT(state, ":");
    usfx_render_put_decimal(state, hit->verse_number);
}

static void ui_put_excerpt(usfx_render_state *state, const usfx_search_hit *hit)
{
    assert(state != NULL);
    assert(hit != NULL);
    assert(hit->excerpt_length_bytes <= USFX_SEARCH_EXCERPT_BYTES_MAX);
    assert(hit->match_offset_bytes <= hit->excerpt_length_bytes);
    assert(hit->match_length_bytes
        <= hit->excerpt_length_bytes - hit->match_offset_bytes);
    if ((hit->flags & USFX_SEARCH_HIT_LEADING_ELLIPSIS) != 0) {
        usfx_render_put_html_text(state, ui_ellipsis,
            (uint32_t)(sizeof(ui_ellipsis) - 1));
    }
    usfx_render_put_html_text(state, hit->excerpt, hit->match_offset_bytes);
    UI_PUT(state, "<mark>");
    usfx_render_put_html_text(state, hit->excerpt + hit->match_offset_bytes,
        hit->match_length_bytes);
    UI_PUT(state, "</mark>");
    usfx_render_put_html_text(state,
        hit->excerpt + hit->match_offset_bytes + hit->match_length_bytes,
        hit->excerpt_length_bytes - hit->match_offset_bytes
            - hit->match_length_bytes);
    if ((hit->flags & USFX_SEARCH_HIT_TRAILING_ELLIPSIS) != 0) {
        usfx_render_put_html_text(state, ui_ellipsis,
            (uint32_t)(sizeof(ui_ellipsis) - 1));
    }
}

// Search hits are links, not buttons: the native hash route owns rendering and
// verse scrolling. This keeps the page's dispatcher limited to its contextual
// prev/next navigation.
static void ui_put_hit_href(usfx_render_state *state, const usfx_doc *doc,
    const usfx_search_hit *hit)
{
    assert(state != NULL);
    assert(doc != NULL);
    assert(hit != NULL);
    assert(hit->book_index < doc->book_count);
    assert(hit->chapter_index < doc->books[hit->book_index].chapter_count);
    const uint32_t chapter_offset = doc->books[hit->book_index].chapter_first
        + hit->chapter_index;
    assert(chapter_offset < doc->chapter_count);
    UI_PUT(state, "href=\"#");
    ui_put_book_code(state, doc, hit->book_index);
    UI_PUT(state, ".");
    usfx_render_put_decimal(state, doc->chapters[chapter_offset].number);
    if (hit->verse_number > 0) {
        UI_PUT(state, ".");
        usfx_render_put_decimal(state, hit->verse_number);
    }
    UI_PUT(state, "\"");
}

static void ui_put_hit(usfx_render_state *state, const usfx_doc *doc,
    const usfx_search_hit *hit)
{
    assert(state != NULL);
    assert(doc != NULL);
    assert(hit != NULL);
    assert(hit->book_index < doc->book_count);
    assert(hit->chapter_index
        < doc->books[hit->book_index].chapter_count);
    UI_PUT(state, "<li><a class=\"search-hit\" ");
    ui_put_hit_href(state, doc, hit);
    UI_PUT(state, "><span class=\"search-reference\">");
    ui_put_reference(state, doc, hit);
    UI_PUT(state, "</span><span class=\"search-excerpt\">");
    ui_put_excerpt(state, hit);
    UI_PUT(state, "</span></a></li>");
}

// Paging is presentation, not search: the caller's offset can be stale after a
// new query, so an out-of-range page resolves to the last one instead of an
// empty list. An empty result set has one empty page at offset zero; doing the
// arithmetic in uint32_t is what makes the lower clamp necessary.
static void ui_search_page(uint32_t hit_count, uint32_t offset,
    uint32_t *page_start_out, uint32_t *page_end_out)
{
    assert(page_start_out != NULL);
    assert(page_end_out != NULL);
    uint32_t start = offset;
    if (hit_count == 0) {
        start = 0;
    } else if (offset >= hit_count) {
        start = ((hit_count - 1) / USFX_SEARCH_HITS_PER_PAGE)
            * USFX_SEARCH_HITS_PER_PAGE;
    }
    uint32_t end = start + USFX_SEARCH_HITS_PER_PAGE;
    if (end > hit_count || end < start) {
        end = hit_count;
    }
    assert(start <= end);
    assert(end <= hit_count);
    *page_start_out = start;
    *page_end_out = end;
}

// The card shows the same validated view the word popup uses, so a miss here
// means the code has no entry — never a rendered empty shell. Lookup needs an
// uppercase code, which a lowercase Strong's shape simply fails to resolve.
static void ui_put_lexicon_card(usfx_render_state *state,
    const usfx_lexicon_view *lexicon, const char *query_bytes,
    uint32_t query_length_bytes)
{
    assert(state != NULL);
    assert(lexicon != NULL);
    assert(query_bytes != NULL || query_length_bytes == 0);
    if (!usfx_search_is_strong_shape(query_bytes, query_length_bytes)) {
        return;
    }
    // The search matches lowercase prefixes numerically, so a lowercase code
    // produces hits; the lexicon lookup is case-sensitive, so normalize the
    // prefix for the card only — the card must appear whenever hits do.
    char code_bytes[16];
    if (query_length_bytes > sizeof(code_bytes)) {
        return;
    }
    memcpy(code_bytes, query_bytes, query_length_bytes);
    if (code_bytes[0] >= 'a' && code_bytes[0] <= 'z') {
        code_bytes[0] = (char)(code_bytes[0] - 'a' + 'A');
    }
    usfx_lexicon_result result;
    if (usfx_lexicon_entry(lexicon, code_bytes, query_length_bytes,
            &result) == 0) {
        return;
    }
    assert(result.primary.length_bytes <= lexicon->string_pool_length_bytes);
    assert(result.primary.offset_bytes
        <= lexicon->string_pool_length_bytes - result.primary.length_bytes);
    assert(result.scholarly.length_bytes <= lexicon->string_pool_length_bytes);
    assert(result.scholarly.offset_bytes
        <= lexicon->string_pool_length_bytes - result.scholarly.length_bytes);
    // Definition text linkifies same-language cues; the card's own prefix is
    // the only language signal available, and references never cross languages.
    bool hebrew = code_bytes[0] == 'H';
    UI_PUT(state, "<div class=\"lexicon-card\"><div class=\"lexicon-code\">");
    usfx_render_put_html_text(state, query_bytes, query_length_bytes);
    UI_PUT(state, "</div>");
    if (result.primary.length_bytes > 0) {
        UI_PUT(state, "<div class=\"lexicon-primary\">");
        usfx_render_put_lexicon_text(state,
            (const char *)(const void *)(lexicon->string_pool
                + result.primary.offset_bytes),
            result.primary.length_bytes, hebrew);
        UI_PUT(state, "</div>");
    }
    if (result.scholarly.length_bytes > 0) {
        UI_PUT(state, "<div class=\"lexicon-scholarly\">");
        usfx_render_put_lexicon_text(state,
            (const char *)(const void *)(lexicon->string_pool
                + result.scholarly.offset_bytes),
            result.scholarly.length_bytes, hebrew);
        UI_PUT(state, "</div>");
    }
    UI_PUT(state, "</div>");
}

static void ui_put_popup_head(usfx_render_state *state,
    const char *word_bytes, uint32_t word_length_bytes,
    const char *code_bytes, uint32_t code_length_bytes)
{
    assert(state != NULL);
    assert(word_bytes != NULL || word_length_bytes == 0);
    assert(code_bytes != NULL || code_length_bytes == 0);
    if (word_length_bytes > 0) {
        UI_PUT(state, "<div class=\"strongs-word\">");
        usfx_render_put_html_text(state, word_bytes, word_length_bytes);
        UI_PUT(state, "</div>");
    }
    UI_PUT(state, "<a class=\"strongs-code\" href=\"#");
    usfx_render_put_html_attribute(state, code_bytes, code_length_bytes);
    UI_PUT(state, "\">");
    usfx_render_put_html_text(state, code_bytes, code_length_bytes);
    UI_PUT(state, "</a>");
}

static void ui_put_popup_lemma(usfx_render_state *state,
    const char *lemma_bytes, uint32_t lemma_length_bytes)
{
    assert(state != NULL);
    assert(lemma_bytes != NULL || lemma_length_bytes == 0);
    if (lemma_length_bytes == 0) {
        return;
    }
    UI_PUT(state, "<div class=\"strongs-lemma\">");
    usfx_render_put_html_text(state, lemma_bytes, lemma_length_bytes);
    UI_PUT(state, "</div>");
}

// The card and the popup share one lookup path: direct indexing needs an
// uppercase code, while human-entered codes are commonly lowercase. Only the
// H/G prefix is folded; the digits stay verbatim so zero padding still resolves.
static void ui_put_popup_layers(usfx_render_state *state,
    const usfx_lexicon_view *lexicon, const char *code_bytes,
    uint32_t code_length_bytes)
{
    assert(state != NULL);
    if (lexicon == NULL) {
        return;
    }
    if (!usfx_search_is_strong_shape(code_bytes, code_length_bytes)) {
        return;
    }
    char code[16];
    if (code_length_bytes > (uint32_t)sizeof(code)) {
        return;
    }
    memcpy(code, code_bytes, code_length_bytes);
    if (code[0] >= 'a' && code[0] <= 'z') {
        code[0] = (char)(code[0] - 'a' + 'A');
    }
    usfx_lexicon_result result;
    if (usfx_lexicon_entry(lexicon, code, code_length_bytes, &result) == 0) {
        return;
    }
    assert(result.primary.length_bytes <= lexicon->string_pool_length_bytes);
    assert(result.primary.offset_bytes
        <= lexicon->string_pool_length_bytes - result.primary.length_bytes);
    assert(result.scholarly.length_bytes <= lexicon->string_pool_length_bytes);
    assert(result.scholarly.offset_bytes
        <= lexicon->string_pool_length_bytes - result.scholarly.length_bytes);
    bool hebrew = code[0] == 'H';
    if (result.primary.length_bytes > 0) {
        UI_PUT(state, "<div class=\"strongs-primary\">");
        usfx_render_put_lexicon_text(state,
            (const char *)(const void *)(lexicon->string_pool
                + result.primary.offset_bytes),
            result.primary.length_bytes, hebrew);
        UI_PUT(state, "</div>");
    }
    if (result.scholarly.length_bytes > 0) {
        UI_PUT(state, "<div class=\"strongs-scholarly\">");
        usfx_render_put_lexicon_text(state,
            (const char *)(const void *)(lexicon->string_pool
                + result.scholarly.offset_bytes),
            result.scholarly.length_bytes, hebrew);
        UI_PUT(state, "</div>");
    }
}

// Only a tagged word has an external definition; an untagged word stays a
// description rather than linking to a bogus H0 page.
static void ui_put_popup_external(usfx_render_state *state,
    const char *code_bytes, uint32_t code_length_bytes)
{
    assert(state != NULL);
    assert(code_bytes != NULL || code_length_bytes == 0);
    if (code_length_bytes == 0) {
        return;
    }
    UI_PUT(state, "<a class=\"strongs-external\" "
        "href=\"https://studybible.info/strongs/");
    usfx_render_put_html_attribute(state, code_bytes, code_length_bytes);
    UI_PUT(state, "\" target=\"_blank\" rel=\"noopener\">lexicon \xE2\x86\x97</a>");
}

usfx_status usfx_render_lexicon_popup(const usfx_lexicon_view *lexicon,
    const char *code_bytes, uint32_t code_length_bytes,
    const char *word_bytes, uint32_t word_length_bytes,
    const char *lemma_bytes, uint32_t lemma_length_bytes,
    char *out_buffer, uint32_t out_capacity_bytes, uint32_t *length_bytes_out,
    usfx_diag *diag_out)
{
    assert(code_bytes != NULL || code_length_bytes == 0);
    assert(word_bytes != NULL || word_length_bytes == 0);
    assert(lemma_bytes != NULL || lemma_length_bytes == 0);
    assert(length_bytes_out != NULL);
    usfx_render_state state;
    // A popup has no compiled doc: it only emits caller-owned spans and reads
    // the optional validated lexicon view, so the pool helpers never run here.
    usfx_render_state_init(&state, NULL, out_buffer, out_capacity_bytes,
        USFX_ERR_HTML_OVERFLOW, diag_out);
    state.current_element = USFX_ELEMENT_NONE;
    ui_put_popup_head(&state, word_bytes, word_length_bytes, code_bytes,
        code_length_bytes);
    ui_put_popup_lemma(&state, lemma_bytes, lemma_length_bytes);
    ui_put_popup_layers(&state, lexicon, code_bytes, code_length_bytes);
    ui_put_popup_external(&state, code_bytes, code_length_bytes);
    return usfx_render_finish(&state, length_bytes_out);
}

// The href embeds the query verbatim, attribute-escaped, so a routed query
// round-trips through the browser's hash and back into the router undecorated.
static void ui_put_control_anchor(usfx_render_state *state,
    const char *query_bytes, uint32_t query_length_bytes, uint32_t offset,
    bool previous)
{
    assert(state != NULL);
    assert(query_bytes != NULL || query_length_bytes == 0);
    assert(offset <= UINT32_MAX - USFX_SEARCH_HITS_PER_PAGE);
    if (previous) {
        UI_PUT(state, "<a class=\"hits-prev\" href=\"#");
    } else {
        UI_PUT(state, "<a class=\"hits-next\" href=\"#");
    }
    usfx_render_put_html_attribute(state, query_bytes, query_length_bytes);
    UI_PUT(state, "@");
    usfx_render_put_decimal(state, offset);
    UI_PUT(state, "\">");
    usfx_render_put_html_text(state, previous ? ui_arrow_prev : ui_arrow_next,
        (uint32_t)(sizeof(ui_arrow_prev) - 1));
    UI_PUT(state, "</a>");
}

// Both controls are always present for a query: a disabled span marks an edge
// so the layout does not jump, mirroring the chapter navigation treatment.
static void ui_put_hit_controls(usfx_render_state *state,
    const char *query_bytes, uint32_t query_length_bytes, uint32_t page_start,
    uint32_t hit_count)
{
    assert(state != NULL);
    assert(query_bytes != NULL || query_length_bytes == 0);
    assert(page_start <= hit_count);
    if (page_start > 0) {
        // Clamp, never strand: a hand-typed non-aligned offset (say @7) still
        // pages back toward the start instead of hitting a dead end.
        uint32_t previous_start = page_start >= USFX_SEARCH_HITS_PER_PAGE
            ? page_start - USFX_SEARCH_HITS_PER_PAGE
            : 0;
        ui_put_control_anchor(state, query_bytes, query_length_bytes,
            previous_start, true);
    } else {
        UI_PUT(state, "<span class=\"hits-prev disabled\" "
            "aria-disabled=\"true\">");
        usfx_render_put_html_text(state, ui_arrow_prev, 3);
        UI_PUT(state, "</span>");
    }
    if (hit_count - page_start > USFX_SEARCH_HITS_PER_PAGE) {
        ui_put_control_anchor(state, query_bytes, query_length_bytes,
            page_start + USFX_SEARCH_HITS_PER_PAGE, false);
    } else {
        UI_PUT(state, "<span class=\"hits-next disabled\" "
            "aria-disabled=\"true\">");
        usfx_render_put_html_text(state, ui_arrow_next, 3);
        UI_PUT(state, "</span>");
    }
}

// The line reports stored hits; a truncated set appends '+' so a reader never
// mistakes the storage cap for the true total. An empty set reads 0–0 of 0.
static void ui_put_hits_range(usfx_render_state *state, uint32_t page_start,
    uint32_t page_end, uint32_t hit_count, uint32_t truncated)
{
    assert(state != NULL);
    assert(page_start <= page_end);
    assert(page_end <= hit_count);
    UI_PUT(state, "<p class=\"hits-range\">Showing ");
    usfx_render_put_decimal(state, hit_count == 0 ? 0 : page_start + 1);
    UI_PUT(state, "\xE2\x80\x93");
    usfx_render_put_decimal(state, page_end);
    UI_PUT(state, " of ");
    usfx_render_put_decimal(state, hit_count);
    if (truncated != 0) {
        UI_PUT(state, "+");
    }
    UI_PUT(state, ".</p>");
}

usfx_status usfx_render_search_hits(const usfx_doc *doc,
    const usfx_search_hit *hits, uint32_t hit_count, uint32_t truncated,
    const usfx_lexicon_view *lexicon, const char *query_bytes,
    uint32_t query_length_bytes, uint32_t offset,
    char *out_buffer, uint32_t out_capacity_bytes, uint32_t *length_bytes_out,
    usfx_diag *diag_out)
{
    assert(doc != NULL);
    assert(hits != NULL || hit_count == 0);
    assert(query_bytes != NULL || query_length_bytes == 0);
    assert(length_bytes_out != NULL);
    usfx_render_state state;
    usfx_render_state_init(&state, doc, out_buffer, out_capacity_bytes,
        USFX_ERR_HTML_OVERFLOW, diag_out);
    state.current_element = USFX_ELEMENT_NONE;
    uint32_t page_start = 0;
    uint32_t page_end = 0;
    ui_search_page(hit_count, offset, &page_start, &page_end);

    UI_PUT(&state, "<div class=\"search-results\">");
    if (query_length_bytes > 0 && lexicon != NULL) {
        ui_put_lexicon_card(&state, lexicon, query_bytes, query_length_bytes);
    }
    if (query_length_bytes > 0) {
        ui_put_hits_range(&state, page_start, page_end, hit_count, truncated);
        ui_put_hit_controls(&state, query_bytes, query_length_bytes, page_start,
            hit_count);
    }
    if (hit_count == 0) {
        if (truncated != 0) {
            UI_PUT(&state, "<p class=\"search-too-many\">Too many matches; "
                "narrow the search.</p>");
        } else {
            UI_PUT(&state, "<p class=\"search-empty\">No matches.</p>");
        }
    } else {
        UI_PUT(&state, "<ul class=\"search-hits\">");
        for (uint32_t index = page_start; index < page_end; index += 1) {
            ui_put_hit(&state, doc, &hits[index]);
            if (state.status != USFX_OK) {
                break;
            }
        }
        UI_PUT(&state, "</ul>");
        if (truncated != 0) {
            UI_PUT(&state, "<p class=\"search-truncated\">Showing the first ");
            usfx_render_put_decimal(&state, hit_count);
            UI_PUT(&state, " matches.</p>");
        }
    }
    UI_PUT(&state, "</div>");
    return usfx_render_finish(&state, length_bytes_out);
}

static void ui_put_book_label(usfx_render_state *state, const usfx_doc *doc,
    uint32_t book_index)
{
    assert(state != NULL);
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    const uint32_t book_id = doc->books[book_index].book;
    const char *name = usfx_book_display_name(book_id);
    assert(name != NULL);
    // OTHER has no code in the id-only accessor; the entry does, so the raw
    // code becomes the primary label here. An unknown id likewise falls back to
    // the code rather than showing the "?" sentinel.
    bool code_primary = book_id == USFX_BOOK_OTHER || name[0] == '?';
    if (code_primary) {
        UI_PUT(state, "<span class=\"book-name\">");
        ui_put_book_code(state, doc, book_index);
        UI_PUT(state, "</span>");
    } else {
        UI_PUT(state, "<span class=\"book-name\">");
        usfx_render_put_html_text(state, name, (uint32_t)strlen(name));
        UI_PUT(state, "</span> <span class=\"book-code\">");
        ui_put_book_code(state, doc, book_index);
        UI_PUT(state, "</span>");
    }
    UI_PUT(state, " <span class=\"chapter-count\">");
    usfx_render_put_decimal(state, doc->books[book_index].chapter_count);
    UI_PUT(state, "</span>");
}

// A one-chapter book stays a plain anchor: an expander that can only ever
// reveal a single link adds a click without adding a choice.
static void ui_put_single_book(usfx_render_state *state, const usfx_doc *doc,
    uint32_t book_index, bool selected)
{
    assert(state != NULL);
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    const usfx_book_entry *book = &doc->books[book_index];
    assert(book->chapter_count == 1);
    assert(book->chapter_first < doc->chapter_count);
    UI_PUT(state, "<li><a class=\"book");
    if (selected) {
        UI_PUT(state, " selected");
    }
    // The first entry's NUMBER, not its index, keeps unusual numbering
    // addressable through the reference scanner.
    UI_PUT(state, "\" href=\"#");
    ui_put_book_code(state, doc, book_index);
    UI_PUT(state, ".");
    usfx_render_put_decimal(state, doc->chapters[book->chapter_first].number);
    UI_PUT(state, "\"");
    if (selected) {
        UI_PUT(state, " aria-current=\"page\"");
    }
    UI_PUT(state, " data-chapter-count=\"1\">");
    ui_put_book_label(state, doc, book_index);
    UI_PUT(state, "</a></li>");
}

// Chapter hrefs use each ENTRY's number, exactly like every other reference;
// the selected chapter is a within-book index, so NONE simply never matches.
static void ui_put_chapter_list(usfx_render_state *state, const usfx_doc *doc,
    uint32_t book_index, uint32_t selected_chapter_index)
{
    assert(state != NULL);
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    const usfx_book_entry *book = &doc->books[book_index];
    assert(book->chapter_first < doc->chapter_count);
    assert(book->chapter_first + book->chapter_count <= doc->chapter_count);
    UI_PUT(state, "<ul class=\"chapters\">");
    for (uint32_t index = 0; index < book->chapter_count; index += 1) {
        const usfx_chapter_entry *chapter =
            &doc->chapters[book->chapter_first + index];
        UI_PUT(state, "<li><a href=\"#");
        ui_put_book_code(state, doc, book_index);
        UI_PUT(state, ".");
        usfx_render_put_decimal(state, chapter->number);
        UI_PUT(state, "\"");
        if (index == selected_chapter_index) {
            UI_PUT(state, " class=\"current\"");
        }
        UI_PUT(state, ">");
        usfx_render_put_decimal(state, chapter->number);
        UI_PUT(state, "</a></li>");
        if (state->status != USFX_OK) {
            break;
        }
    }
    UI_PUT(state, "</ul>");
}

// details/summary is native disclosure: no JS handler, no hidden state, and a
// keyboard-accessible accordion in every browser. The selected book opens and
// its summary carries the same selection hooks as the old anchor.
static void ui_put_accordion_book(usfx_render_state *state, const usfx_doc *doc,
    uint32_t book_index, bool selected, uint32_t selected_chapter_index)
{
    assert(state != NULL);
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    assert(doc->books[book_index].chapter_count > 1);
    UI_PUT(state, "<li><details class=\"book\"");
    if (selected) {
        UI_PUT(state, " open");
    }
    UI_PUT(state, "><summary");
    if (selected) {
        UI_PUT(state, " class=\"selected\" aria-current=\"page\"");
    }
    UI_PUT(state, ">");
    ui_put_book_label(state, doc, book_index);
    UI_PUT(state, "</summary>");
    ui_put_chapter_list(state, doc, book_index, selected_chapter_index);
    UI_PUT(state, "</details></li>");
}

usfx_status usfx_render_book_list(const usfx_doc *doc,
    uint32_t selected_book_index, uint32_t selected_chapter_index,
    char *out_buffer, uint32_t out_capacity_bytes, uint32_t *length_bytes_out,
    usfx_diag *diag_out)
{
    assert(doc != NULL);
    assert(length_bytes_out != NULL);
    usfx_render_state state;
    usfx_render_state_init(&state, doc, out_buffer, out_capacity_bytes,
        USFX_ERR_HTML_OVERFLOW, diag_out);
    state.current_element = USFX_ELEMENT_NONE;

    UI_PUT(&state, "<nav class=\"book-list\" aria-label=\"Books\"><ul>");
    for (uint32_t index = 0; index < doc->book_count; index += 1) {
        const usfx_book_entry *book = &doc->books[index];
        assert(book->chapter_count > 0);
        bool selected = index == selected_book_index;
        if (book->chapter_count == 1) {
            ui_put_single_book(&state, doc, index, selected);
        } else {
            ui_put_accordion_book(&state, doc, index, selected,
                selected ? selected_chapter_index : USFX_INDEX_NONE);
        }
        if (state.status != USFX_OK) {
            break;
        }
    }
    UI_PUT(&state, "</ul></nav>");
    return usfx_render_finish(&state, length_bytes_out);
}

static uint32_t ui_nav_chapter_number(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index)
{
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    assert(chapter_index < doc->books[book_index].chapter_count);
    uint32_t offset = doc->books[book_index].chapter_first + chapter_index;
    assert(offset < doc->chapter_count);
    return doc->chapters[offset].number;
}

static void ui_put_nav_anchor(usfx_render_state *state, const usfx_doc *doc,
    uint32_t book_index, uint32_t chapter_index, bool previous)
{
    assert(state != NULL);
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    assert(chapter_index < doc->books[book_index].chapter_count);
    if (previous) {
        UI_PUT(state, "<a class=\"chapter-nav-prev\" href=\"#");
    } else {
        UI_PUT(state, "<a class=\"chapter-nav-next\" href=\"#");
    }
    ui_put_book_code(state, doc, book_index);
    UI_PUT(state, ".");
    usfx_render_put_decimal(state, ui_nav_chapter_number(doc, book_index,
        chapter_index));
    UI_PUT(state, "\">");
    if (previous) {
        UI_PUT(state, "\xE2\x86\x90 ");
    }
    ui_put_book_code(state, doc, book_index);
    UI_PUT(state, " ");
    usfx_render_put_decimal(state, ui_nav_chapter_number(doc, book_index,
        chapter_index));
    if (!previous) {
        UI_PUT(state, " \xE2\x86\x92");
    }
    UI_PUT(state, "</a>");
}

static void ui_put_nav_edge(usfx_render_state *state, bool previous)
{
    assert(state != NULL);
    if (previous) {
        UI_PUT(state, "<span class=\"chapter-nav-prev disabled\" "
            "aria-disabled=\"true\">\xE2\x86\x90 Previous</span>");
    } else {
        UI_PUT(state, "<span class=\"chapter-nav-next disabled\" "
            "aria-disabled=\"true\">Next \xE2\x86\x92</span>");
    }
}

usfx_status usfx_render_chapter_nav(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index, char *out_buffer, uint32_t out_capacity_bytes,
    uint32_t *length_bytes_out, usfx_diag *diag_out)
{
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    assert(chapter_index < doc->books[book_index].chapter_count);
    assert(length_bytes_out != NULL);
    usfx_render_state state;
    usfx_render_state_init(&state, doc, out_buffer, out_capacity_bytes,
        USFX_ERR_HTML_OVERFLOW, diag_out);
    state.current_element = USFX_ELEMENT_NONE;

    uint32_t neighbor_book = USFX_INDEX_NONE;
    uint32_t neighbor_chapter = USFX_INDEX_NONE;
    uint32_t found = 0;
    usfx_status status = usfx_nav_neighbor(doc, book_index, chapter_index, -1,
        &neighbor_book, &neighbor_chapter, &found);
    assert(status == USFX_OK);
    if (found) {
        ui_put_nav_anchor(&state, doc, neighbor_book, neighbor_chapter, true);
    } else {
        ui_put_nav_edge(&state, true);
    }

    status = usfx_nav_neighbor(doc, book_index, chapter_index, 1,
        &neighbor_book, &neighbor_chapter, &found);
    assert(status == USFX_OK);
    (void)status; // Assertions compile out in release builds.
    if (found) {
        ui_put_nav_anchor(&state, doc, neighbor_book, neighbor_chapter, false);
    } else {
        ui_put_nav_edge(&state, false);
    }

    return usfx_render_finish(&state, length_bytes_out);
}

usfx_status usfx_nav_neighbor(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index, int32_t delta, uint32_t *neighbor_book_index,
    uint32_t *neighbor_chapter_index, uint32_t *found_out)
{
    assert(doc != NULL);
    assert(book_index < doc->book_count);
    assert(chapter_index < doc->books[book_index].chapter_count);
    assert(delta == -1 || delta == 1);
    assert(neighbor_book_index != NULL);
    assert(neighbor_chapter_index != NULL);
    assert(found_out != NULL);

    const uint32_t ordinal = doc->books[book_index].chapter_first + chapter_index;
    assert(ordinal < doc->chapter_count);
    int64_t target = (int64_t)ordinal + (int64_t)delta;
    if (target < 0 || target >= (int64_t)doc->chapter_count) {
        *neighbor_book_index = USFX_INDEX_NONE;
        *neighbor_chapter_index = USFX_INDEX_NONE;
        *found_out = 0;
        return USFX_OK;
    }
    uint32_t target_ordinal = (uint32_t)target;
    uint32_t target_book = doc->chapters[target_ordinal].book_index;
    assert(target_book < doc->book_count);
    uint32_t target_chapter = target_ordinal
        - doc->books[target_book].chapter_first;
    assert(target_chapter < doc->books[target_book].chapter_count);
    *neighbor_book_index = target_book;
    *neighbor_chapter_index = target_chapter;
    *found_out = 1;
    return USFX_OK;
}
