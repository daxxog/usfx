// wasm_main.c — wasm32-freestanding adapter over the usfx library.
//
// One fixed arena, one fixed linear memory, no libc. The arena starts with one
// shared input buffer, then holds four document slots: slot 0 is the WEB full
// Bible, slot 1 a Greek NT, slot 2 the Strong's-tagged KJV, slot 3 the tagged
// Hebrew MT. A selected-slot index decides which slot every document-aware
// export reads, so the page can render panes from one module without copying
// documents back and forth. The lexicon and the small word-popup staging area
// are global. Every wrapper validates indices so a bad JS call returns a
// sentinel instead of trapping the module; valid C callers keep the M2 model.
//
// This file must only be compiled by the wasm build. The native test suites
// include usfx_wasm.h for the layout assertions but never this translation unit.
//
// SPDX-License-Identifier: MIT

#if !defined(__wasm__)
#error "src/wasm_main.c is part of the wasm build only"
#endif

#include "usfx.h"
#include "usfx_wasm.h"
#include "lexicon.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#if defined(__wasm__)
#define USFX_WASM_EXPORT(name) __attribute__((export_name(name)))
#else
#define USFX_WASM_EXPORT(name)
#endif

typedef struct usfx_wasm_slot0 {
    usfx_record records[USFX_WASM_RECORDS_MAX];
    char pool[USFX_WASM_POOL_BYTES_MAX];
    usfx_book_entry books[USFX_WASM_BOOKS_MAX];
    usfx_chapter_entry chapters[USFX_WASM_CHAPTERS_MAX];
    usfx_verse_entry verses[USFX_WASM_VERSES_MAX];
    char html[USFX_WASM_HTML_BYTES_MAX];
} usfx_wasm_slot0;

typedef struct usfx_wasm_slot1 {
    usfx_record records[USFX_WASM_SLOT1_RECORDS_MAX];
    char pool[USFX_WASM_SLOT1_POOL_BYTES_MAX];
    usfx_book_entry books[USFX_WASM_SLOT1_BOOKS_MAX];
    usfx_chapter_entry chapters[USFX_WASM_SLOT1_CHAPTERS_MAX];
    usfx_verse_entry verses[USFX_WASM_SLOT1_VERSES_MAX];
    char html[USFX_WASM_HTML_BYTES_MAX];
} usfx_wasm_slot1;

// The KJV is a full Bible too, so slot 2 is the slot 0 layout under another
// name — one definition keeps their capacities and offsets provably identical.
typedef usfx_wasm_slot0 usfx_wasm_slot2;

typedef struct usfx_wasm_slot3 {
    usfx_record records[USFX_WASM_SLOT3_RECORDS_MAX];
    char pool[USFX_WASM_SLOT3_POOL_BYTES_MAX];
    usfx_book_entry books[USFX_WASM_SLOT3_BOOKS_MAX];
    usfx_chapter_entry chapters[USFX_WASM_SLOT3_CHAPTERS_MAX];
    usfx_verse_entry verses[USFX_WASM_SLOT3_VERSES_MAX];
    char html[USFX_WASM_HTML_BYTES_MAX];
} usfx_wasm_slot3;

// Only one document is uploaded at a time, so every slot compiles from the same
// input bytes at the front of the arena; compiled regions stay per-slot.
typedef struct usfx_wasm_arena {
    char input[USFX_WASM_INPUT_BYTES_MAX];
    usfx_wasm_slot0 slot0;
    usfx_wasm_slot1 slot1;
    usfx_wasm_slot2 slot2;
    usfx_wasm_slot3 slot3;
    char lexicon[USFX_WASM_LEXICON_BYTES_MAX];
} usfx_wasm_arena;

// The compile-time layout contract. Pinning each slot's size and the total
// means a drifted constant fails the wasm build before memory is reserved.
_Static_assert(sizeof(usfx_record) == 8, "records must stay eight bytes");
_Static_assert(sizeof(usfx_book_entry) == 7 * sizeof(uint32_t),
    "book entry layout changed");
_Static_assert(sizeof(usfx_chapter_entry) == 7 * sizeof(uint32_t),
    "chapter entry layout changed");
_Static_assert(sizeof(usfx_verse_entry) == 4 * sizeof(uint32_t),
    "verse entry layout changed");
_Static_assert(USFX_WASM_INPUT_BYTES_MAX % 8 == 0,
    "shared input must stay aligned");
_Static_assert(USFX_WASM_RECORDS_MAX <= UINT32_MAX / sizeof(usfx_record),
    "slot 0 records byte count must fit uint32_t");
_Static_assert(USFX_WASM_SLOT1_RECORDS_MAX <= UINT32_MAX / sizeof(usfx_record),
    "slot 1 records byte count must fit uint32_t");
_Static_assert(USFX_WASM_BOOKS_MAX <= UINT32_MAX,
    "slot 0 books count must fit uint32_t");
_Static_assert(USFX_WASM_CHAPTERS_MAX <= UINT32_MAX,
    "slot 0 chapters count must fit uint32_t");
_Static_assert(USFX_WASM_VERSES_MAX <= UINT32_MAX,
    "slot 0 verses count must fit uint32_t");
_Static_assert(USFX_WASM_SLOT1_BOOKS_MAX <= UINT32_MAX,
    "slot 1 books count must fit uint32_t");
_Static_assert(USFX_WASM_SLOT1_CHAPTERS_MAX <= UINT32_MAX,
    "slot 1 chapters count must fit uint32_t");
_Static_assert(USFX_WASM_SLOT1_VERSES_MAX <= UINT32_MAX,
    "slot 1 verses count must fit uint32_t");
_Static_assert(sizeof(usfx_wasm_slot0) == 77716480u,
    "slot 0 region sizes changed");
_Static_assert(sizeof(usfx_wasm_slot1) == 30686976u,
    "slot 1 region sizes changed");
_Static_assert(sizeof(usfx_wasm_slot2) == sizeof(usfx_wasm_slot0),
    "slot 2 must mirror the full-Bible slot");
_Static_assert(sizeof(usfx_wasm_slot3) == 60876544u,
    "slot 3 region sizes changed");
_Static_assert(USFX_WASM_SLOT3_RECORDS_MAX <= UINT32_MAX / sizeof(usfx_record),
    "slot 3 records byte count must fit uint32_t");
_Static_assert(USFX_WASM_ARENA_BYTES
        == USFX_WASM_INPUT_BYTES_MAX + sizeof(usfx_wasm_slot0)
            + sizeof(usfx_wasm_slot1) + sizeof(usfx_wasm_slot2)
            + sizeof(usfx_wasm_slot3) + USFX_WASM_LEXICON_BYTES_MAX,
    "arena constants and member sizes disagree");
_Static_assert(sizeof(usfx_wasm_arena) == USFX_WASM_ARENA_BYTES,
    "arena must have no unexpected padding");
_Static_assert(USFX_WASM_ARENA_BYTES + USFX_WASM_STACK_BYTES
        + USFX_WASM_STATIC_BYTES_MAX <= USFX_WASM_MEMORY_BYTES,
    "linear memory must cover arena, stack, and static scratch");
_Static_assert(USFX_WASM_SEARCH_QUERY_BYTES_MAX == USFX_SEARCH_QUERY_BYTES_MAX,
    "wasm query capacity must match the search contract");
_Static_assert(USFX_WASM_SEARCH_HITS_BYTES
        == USFX_WASM_SEARCH_HITS_MAX * sizeof(usfx_search_hit),
    "hit region must exactly cover the hit array");
_Static_assert(USFX_WASM_SEARCH_HITS_BYTES < USFX_WASM_HTML_BYTES_MAX,
    "hit prefix must leave fragment output space");
_Static_assert(USFX_WASM_HTML_OUTPUT_BYTES_MAX == USFX_WASM_HTML_BYTES_MAX
        - USFX_WASM_SEARCH_HITS_BYTES,
    "fragment output capacity must follow the hit prefix");
_Static_assert(USFX_WASM_HTML_OUTPUT_BYTES_MAX >= 110106u,
    "fragment output must still fit the largest measured chapter");
_Static_assert(USFX_WASM_HTML_OUTPUT_BYTES_MAX >= (128u * 1024u),
    "fragment output must keep the M4 chapter headroom");
_Static_assert(offsetof(usfx_wasm_slot0, html) % sizeof(uint32_t) == 0,
    "slot 0 hit array must be naturally aligned");
_Static_assert(offsetof(usfx_wasm_slot1, html) % sizeof(uint32_t) == 0,
    "slot 1 hit array must be naturally aligned");
_Static_assert(offsetof(usfx_wasm_slot2, html) % sizeof(uint32_t) == 0,
    "slot 2 hit array must be naturally aligned");
_Static_assert(offsetof(usfx_wasm_slot3, html) % sizeof(uint32_t) == 0,
    "slot 3 hit array must be naturally aligned");
_Static_assert(offsetof(usfx_wasm_arena, lexicon) % sizeof(uint32_t) == 0,
    "lexicon blob must be naturally aligned");
_Static_assert(USFX_SEARCH_HITS_PER_PAGE <= USFX_WASM_SEARCH_HITS_MAX,
    "one results page must fit inside the stored hit cap");

// All per-slot state in one object. The wrappers read it through wasm_state()
// so no export can accidentally mix slot 0's document with slot 1's results.
typedef struct usfx_wasm_slot_state {
    usfx_doc doc;
    usfx_diag diag;
    uint32_t html_length_bytes;
    char search_query[USFX_WASM_SEARCH_QUERY_BYTES_MAX];
    uint32_t search_query_length_bytes;
    uint32_t search_hit_count_bytes;
    uint32_t search_truncated_flag;
    uint32_t nav_book_index_value;
    uint32_t nav_chapter_index_value;
    uint32_t ref_book_index_value;
    uint32_t ref_chapter_index_value;
    uint32_t ref_verse_number_value;
    uint32_t route_book_index_value;
    uint32_t route_chapter_index_value;
    uint32_t route_verse_number_value;
    uint32_t route_query_offset_value;
    uint32_t route_query_length_value;
    uint32_t route_search_offset_value;
} usfx_wasm_slot_state;

// A pointer/capacity view of one slot's arena regions. Slots 0 and 2 share a
// size but occupy different memory, so this is the one place that dispatches.
typedef struct usfx_wasm_regions {
    usfx_record *records;
    uint32_t records_capacity;
    char *pool;
    uint32_t pool_capacity_bytes;
    usfx_book_entry *books;
    uint32_t books_capacity;
    usfx_chapter_entry *chapters;
    uint32_t chapters_capacity;
    usfx_verse_entry *verses;
    uint32_t verses_capacity;
    char *html;
    uint32_t html_capacity_bytes;
} usfx_wasm_regions;

static usfx_wasm_arena wasm_arena;
static usfx_wasm_slot_state wasm_slots[USFX_WASM_SLOT_COUNT];
static uint32_t wasm_selected_slot;
static usfx_lexicon_view wasm_lexicon_view;
static usfx_lexicon_result wasm_lexicon_result;
static bool wasm_lexicon_ready_flag;
// A popup needs three caller-owned spans for one event; keeping them in static
// memory avoids allocating for every hover and keeps the C ABI document-free.
static char wasm_popup_scratch[USFX_WASM_POPUP_SCRATCH_BYTES_MAX];

_Static_assert(sizeof(wasm_slots) / sizeof(wasm_slots[0]) == USFX_WASM_SLOT_COUNT,
    "one state object per slot");
_Static_assert(sizeof(wasm_slots[0].search_query) == USFX_WASM_SEARCH_QUERY_BYTES_MAX,
    "static query region size changed");
_Static_assert(sizeof(wasm_popup_scratch) == USFX_WASM_POPUP_SCRATCH_BYTES_MAX,
    "popup staging area size changed");
_Static_assert(USFX_WASM_POPUP_SCRATCH_BYTES_MAX <= USFX_WASM_STATIC_BYTES_MAX,
    "popup staging area must fit the static budget");

static uint32_t wasm_slot_index(void)
{
    assert(USFX_WASM_SLOT_COUNT == 4u);
    assert(wasm_selected_slot < USFX_WASM_SLOT_COUNT);
    return wasm_selected_slot;
}

static usfx_wasm_slot_state *wasm_state(void)
{
    assert(wasm_slot_index() < USFX_WASM_SLOT_COUNT);
    assert(sizeof(wasm_slots) / sizeof(wasm_slots[0]) == USFX_WASM_SLOT_COUNT);
    return &wasm_slots[wasm_slot_index()];
}

static void wasm_slot_state_reset(usfx_wasm_slot_state *state)
{
    assert(state != NULL);
    assert(sizeof(state->search_query) == USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    state->doc = (usfx_doc){0};
    state->diag = (usfx_diag){0};
    state->html_length_bytes = 0;
    memset(state->search_query, 0, sizeof(state->search_query));
    state->search_query_length_bytes = 0;
    state->search_hit_count_bytes = 0;
    state->search_truncated_flag = 0;
    state->nav_book_index_value = USFX_INDEX_NONE;
    state->nav_chapter_index_value = USFX_INDEX_NONE;
    state->ref_book_index_value = USFX_INDEX_NONE;
    state->ref_chapter_index_value = USFX_INDEX_NONE;
    state->ref_verse_number_value = 0;
    state->route_book_index_value = 0;
    state->route_chapter_index_value = 0;
    state->route_verse_number_value = 0;
    state->route_query_offset_value = 0;
    state->route_query_length_value = 0;
    state->route_search_offset_value = 0;
}

static void wasm_slot_regions(uint32_t slot, usfx_wasm_regions *out)
{
    assert(slot < USFX_WASM_SLOT_COUNT);
    assert(out != NULL);
    if (slot == USFX_WASM_SLOT0) {
        out->records = wasm_arena.slot0.records;
        out->records_capacity = USFX_WASM_RECORDS_MAX;
        out->pool = wasm_arena.slot0.pool;
        out->pool_capacity_bytes = USFX_WASM_POOL_BYTES_MAX;
        out->books = wasm_arena.slot0.books;
        out->books_capacity = USFX_WASM_BOOKS_MAX;
        out->chapters = wasm_arena.slot0.chapters;
        out->chapters_capacity = USFX_WASM_CHAPTERS_MAX;
        out->verses = wasm_arena.slot0.verses;
        out->verses_capacity = USFX_WASM_VERSES_MAX;
        out->html = wasm_arena.slot0.html;
        out->html_capacity_bytes = USFX_WASM_HTML_BYTES_MAX;
    } else if (slot == USFX_WASM_SLOT1) {
        out->records = wasm_arena.slot1.records;
        out->records_capacity = USFX_WASM_SLOT1_RECORDS_MAX;
        out->pool = wasm_arena.slot1.pool;
        out->pool_capacity_bytes = USFX_WASM_SLOT1_POOL_BYTES_MAX;
        out->books = wasm_arena.slot1.books;
        out->books_capacity = USFX_WASM_SLOT1_BOOKS_MAX;
        out->chapters = wasm_arena.slot1.chapters;
        out->chapters_capacity = USFX_WASM_SLOT1_CHAPTERS_MAX;
        out->verses = wasm_arena.slot1.verses;
        out->verses_capacity = USFX_WASM_SLOT1_VERSES_MAX;
        out->html = wasm_arena.slot1.html;
        out->html_capacity_bytes = USFX_WASM_HTML_BYTES_MAX;
    } else if (slot == USFX_WASM_SLOT2) {
        out->records = wasm_arena.slot2.records;
        out->records_capacity = USFX_WASM_RECORDS_MAX;
        out->pool = wasm_arena.slot2.pool;
        out->pool_capacity_bytes = USFX_WASM_POOL_BYTES_MAX;
        out->books = wasm_arena.slot2.books;
        out->books_capacity = USFX_WASM_BOOKS_MAX;
        out->chapters = wasm_arena.slot2.chapters;
        out->chapters_capacity = USFX_WASM_CHAPTERS_MAX;
        out->verses = wasm_arena.slot2.verses;
        out->verses_capacity = USFX_WASM_VERSES_MAX;
        out->html = wasm_arena.slot2.html;
        out->html_capacity_bytes = USFX_WASM_HTML_BYTES_MAX;
    } else {
        assert(slot == USFX_WASM_SLOT3);
        out->records = wasm_arena.slot3.records;
        out->records_capacity = USFX_WASM_SLOT3_RECORDS_MAX;
        out->pool = wasm_arena.slot3.pool;
        out->pool_capacity_bytes = USFX_WASM_SLOT3_POOL_BYTES_MAX;
        out->books = wasm_arena.slot3.books;
        out->books_capacity = USFX_WASM_SLOT3_BOOKS_MAX;
        out->chapters = wasm_arena.slot3.chapters;
        out->chapters_capacity = USFX_WASM_SLOT3_CHAPTERS_MAX;
        out->verses = wasm_arena.slot3.verses;
        out->verses_capacity = USFX_WASM_SLOT3_VERSES_MAX;
        out->html = wasm_arena.slot3.html;
        out->html_capacity_bytes = USFX_WASM_HTML_BYTES_MAX;
    }
}

static usfx_search_hit *wasm_search_hits(void)
{
    usfx_wasm_regions regions;
    wasm_slot_regions(wasm_slot_index(), &regions);
    assert(offsetof(usfx_wasm_slot0, html) % sizeof(uint32_t) == 0);
    assert(offsetof(usfx_wasm_slot1, html) % sizeof(uint32_t) == 0);
    assert(offsetof(usfx_wasm_slot3, html) % sizeof(uint32_t) == 0);
    assert(USFX_WASM_SEARCH_HITS_BYTES <= regions.html_capacity_bytes);
    return (usfx_search_hit *)(void *)regions.html;
}

static char *wasm_html_output(void)
{
    usfx_wasm_regions regions;
    wasm_slot_regions(wasm_slot_index(), &regions);
    assert(USFX_WASM_SEARCH_HITS_BYTES < regions.html_capacity_bytes);
    assert(USFX_WASM_HTML_OUTPUT_BYTES_MAX <= regions.html_capacity_bytes);
    return regions.html + USFX_WASM_SEARCH_HITS_BYTES;
}

static uint32_t wasm_pointer(const void *pointer)
{
    assert(pointer != NULL);
    uintptr_t value = (uintptr_t)pointer;
    assert(value <= (uintptr_t)UINT32_MAX);
    return (uint32_t)value;
}

static bool wasm_book_exists(uint32_t book_index)
{
    assert(book_index <= UINT32_MAX);
    assert(USFX_WASM_BOOKS_MAX > 0);
    return book_index < wasm_state()->doc.book_count;
}

static bool wasm_chapter_exists(uint32_t book_index, uint32_t chapter_index)
{
    assert(book_index <= UINT32_MAX);
    assert(chapter_index <= UINT32_MAX);
    if (!wasm_book_exists(book_index)) {
        return false;
    }
    return chapter_index < wasm_state()->doc.books[book_index].chapter_count;
}

USFX_WASM_EXPORT("usfx_wasm_init")
uint32_t usfx_wasm_init(void)
{
    assert(USFX_WASM_ABI_VERSION == 1u);
    assert(USFX_WASM_MEMORY_BYTES % 65536u == 0);
    for (uint32_t slot = 0; slot < USFX_WASM_SLOT_COUNT; slot += 1) {
        wasm_slot_state_reset(&wasm_slots[slot]);
    }
    wasm_selected_slot = USFX_WASM_SLOT0;
    wasm_lexicon_view = (usfx_lexicon_view){0};
    wasm_lexicon_result = (usfx_lexicon_result){0};
    wasm_lexicon_ready_flag = false;
    memset(wasm_popup_scratch, 0, sizeof(wasm_popup_scratch));
    return USFX_WASM_ABI_VERSION;
}

USFX_WASM_EXPORT("usfx_wasm_arena_bytes")
uint32_t usfx_wasm_arena_bytes(void)
{
    assert(sizeof(usfx_wasm_arena) == USFX_WASM_ARENA_BYTES);
    assert(USFX_WASM_ARENA_BYTES > 0);
    return USFX_WASM_ARENA_BYTES;
}

USFX_WASM_EXPORT("usfx_wasm_memory_bytes")
uint32_t usfx_wasm_memory_bytes(void)
{
    assert(USFX_WASM_MEMORY_BYTES <= UINT32_MAX);
    assert(USFX_WASM_MEMORY_BYTES > USFX_WASM_ARENA_BYTES);
    return USFX_WASM_MEMORY_BYTES;
}

USFX_WASM_EXPORT("usfx_wasm_select_slot")
uint32_t usfx_wasm_select_slot(uint32_t slot)
{
    assert(USFX_WASM_SLOT_COUNT == 4u);
    assert(wasm_slot_index() < USFX_WASM_SLOT_COUNT);
    // An out-of-range selection is a JS data error, not a programmer error:
    // keep the previous slot usable so one bad call cannot strand the page.
    if (slot >= USFX_WASM_SLOT_COUNT) {
        return USFX_WASM_STATUS_BAD_INDEX;
    }
    wasm_selected_slot = slot;
    return slot;
}

USFX_WASM_EXPORT("usfx_wasm_input_ptr")
uint32_t usfx_wasm_input_ptr(void)
{
    assert(sizeof(wasm_arena.input) == USFX_WASM_INPUT_BYTES_MAX);
    assert(USFX_WASM_INPUT_BYTES_MAX > 0);
    return wasm_pointer(wasm_arena.input);
}

USFX_WASM_EXPORT("usfx_wasm_input_capacity")
uint32_t usfx_wasm_input_capacity(void)
{
    assert(USFX_WASM_INPUT_BYTES_MAX <= USFX_WASM_MEMORY_BYTES);
    assert(USFX_WASM_INPUT_BYTES_MAX > 0);
    return USFX_WASM_INPUT_BYTES_MAX;
}

USFX_WASM_EXPORT("usfx_wasm_compile")
uint32_t usfx_wasm_compile(uint32_t length_bytes)
{
    assert(USFX_WASM_SLOT_COUNT == 4u);
    usfx_wasm_regions regions;
    wasm_slot_regions(wasm_slot_index(), &regions);
    usfx_wasm_slot_state *state = wasm_state();
    wasm_slot_state_reset(state);
    assert(regions.records_capacity > 0);
    assert(regions.pool_capacity_bytes > 0);
    assert(USFX_WASM_INPUT_BYTES_MAX > 0);
    if (length_bytes > USFX_WASM_INPUT_BYTES_MAX) {
        return USFX_ERR_INPUT_TOO_LARGE;
    }
    usfx_compile_buffers buffers;
    buffers.records = regions.records;
    buffers.records_capacity = regions.records_capacity;
    buffers.pool = regions.pool;
    buffers.pool_capacity_bytes = regions.pool_capacity_bytes;
    buffers.books = regions.books;
    buffers.books_capacity = regions.books_capacity;
    buffers.chapters = regions.chapters;
    buffers.chapters_capacity = regions.chapters_capacity;
    buffers.verses = regions.verses;
    buffers.verses_capacity = regions.verses_capacity;
    return usfx_compile(wasm_arena.input, length_bytes, &buffers, &state->doc,
        &state->diag);
}

USFX_WASM_EXPORT("usfx_wasm_diag_line")
uint32_t usfx_wasm_diag_line(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->diag.element < USFX_ELEMENT_COUNT);
    assert(state->diag.line <= UINT32_MAX);
    return state->diag.line;
}

USFX_WASM_EXPORT("usfx_wasm_diag_column")
uint32_t usfx_wasm_diag_column(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->diag.element < USFX_ELEMENT_COUNT);
    assert(state->diag.column <= UINT32_MAX);
    return state->diag.column;
}

USFX_WASM_EXPORT("usfx_wasm_diag_byte_offset")
uint32_t usfx_wasm_diag_byte_offset(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->diag.byte_offset <= USFX_WASM_RECORDS_MAX
        || state->diag.byte_offset <= USFX_WASM_INPUT_BYTES_MAX);
    assert(state != NULL);
    return state->diag.byte_offset;
}

USFX_WASM_EXPORT("usfx_wasm_diag_element")
uint32_t usfx_wasm_diag_element(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->diag.element < USFX_ELEMENT_COUNT);
    assert(state != NULL);
    return state->diag.element;
}

USFX_WASM_EXPORT("usfx_wasm_status_string_ptr")
uint32_t usfx_wasm_status_string_ptr(uint32_t status)
{
    assert(usfx_status_string(status) != NULL);
    assert(status <= UINT32_MAX);
    return wasm_pointer(usfx_status_string(status));
}

USFX_WASM_EXPORT("usfx_wasm_status_string_length")
uint32_t usfx_wasm_status_string_length(uint32_t status)
{
    assert(usfx_status_string(status) != NULL);
    uint32_t length = (uint32_t)strlen(usfx_status_string(status));
    assert(length <= UINT32_MAX);
    return length;
}

USFX_WASM_EXPORT("usfx_wasm_element_name_ptr")
uint32_t usfx_wasm_element_name_ptr(uint32_t element)
{
    assert(usfx_element_name(element) != NULL);
    assert(element <= UINT32_MAX);
    return wasm_pointer(usfx_element_name(element));
}

USFX_WASM_EXPORT("usfx_wasm_element_name_length")
uint32_t usfx_wasm_element_name_length(uint32_t element)
{
    assert(usfx_element_name(element) != NULL);
    uint32_t length = (uint32_t)strlen(usfx_element_name(element));
    assert(length <= UINT32_MAX);
    return length;
}

USFX_WASM_EXPORT("usfx_wasm_book_count")
uint32_t usfx_wasm_book_count(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->doc.book_count <= USFX_WASM_BOOKS_MAX);
    assert(state->doc.chapter_count <= USFX_WASM_CHAPTERS_MAX);
    return state->doc.book_count;
}

USFX_WASM_EXPORT("usfx_wasm_book_id")
uint32_t usfx_wasm_book_id(uint32_t book_index)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(book_index <= UINT32_MAX);
    assert(state->doc.book_count <= USFX_WASM_BOOKS_MAX);
    if (!wasm_book_exists(book_index)) {
        return USFX_BOOK_NONE;
    }
    return state->doc.books[book_index].book;
}

USFX_WASM_EXPORT("usfx_wasm_book_code_ptr")
uint32_t usfx_wasm_book_code_ptr(uint32_t book_index)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(book_index <= UINT32_MAX);
    assert(state->doc.pool_length_bytes <= USFX_WASM_POOL_BYTES_MAX);
    if (!wasm_book_exists(book_index)) {
        return 0;
    }
    const usfx_book_entry *book = &state->doc.books[book_index];
    if (book->code_length_bytes == 0) {
        return 0;
    }
    return wasm_pointer(state->doc.pool + book->code_offset_bytes);
}

USFX_WASM_EXPORT("usfx_wasm_book_code_length")
uint32_t usfx_wasm_book_code_length(uint32_t book_index)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(book_index <= UINT32_MAX);
    assert(USFX_WASM_BOOKS_MAX > 0);
    if (!wasm_book_exists(book_index)) {
        return 0;
    }
    return state->doc.books[book_index].code_length_bytes;
}

USFX_WASM_EXPORT("usfx_wasm_code_testament")
uint32_t usfx_wasm_code_testament(uint32_t code)
{
    char code_bytes[3];
    assert(sizeof(code_bytes) == 3u);
    assert(USFX_BOOK_COUNT > USFX_BOOK_OTHER);
    if ((code >> 24) != 0) {
        return 2;
    }
    code_bytes[0] = (char)(code & 0xFFu);
    code_bytes[1] = (char)((code >> 8) & 0xFFu);
    code_bytes[2] = (char)((code >> 16) & 0xFFu);
    uint32_t book = usfx_book_lookup(code_bytes, sizeof(code_bytes));
    assert(book < USFX_BOOK_COUNT);
    return usfx_book_testament(book);
}

USFX_WASM_EXPORT("usfx_wasm_book_index_of_code")
uint32_t usfx_wasm_book_index_of_code(uint32_t code_length_bytes)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(sizeof(state->search_query) == USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    assert(USFX_WASM_SEARCH_QUERY_BYTES_MAX == USFX_SEARCH_QUERY_BYTES_MAX);
    // The selected slot's query scratch is shared with search; callers write
    // the code there before this lookup. No document, an oversized code, and a
    // miss all collapse to the one sentinel the JS boundary understands.
    if (state->doc.book_count == 0
        || code_length_bytes > USFX_WASM_SEARCH_QUERY_BYTES_MAX) {
        return USFX_WASM_STATUS_BAD_INDEX;
    }
    uint32_t index = usfx_doc_book_index_of_code(&state->doc,
        state->search_query, code_length_bytes);
    return index == USFX_INDEX_NONE ? USFX_WASM_STATUS_BAD_INDEX : index;
}

USFX_WASM_EXPORT("usfx_wasm_find_reference")
uint32_t usfx_wasm_find_reference(uint32_t reference_length_bytes)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(sizeof(state->search_query) == USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    assert(USFX_WASM_SEARCH_QUERY_BYTES_MAX == USFX_SEARCH_QUERY_BYTES_MAX);
    state->ref_book_index_value = USFX_INDEX_NONE;
    state->ref_chapter_index_value = USFX_INDEX_NONE;
    state->ref_verse_number_value = 0;
    // The reference uses the same transient scratch as search and raw-code
    // lookup; an oversized string is a miss, not a trap at the JS boundary.
    if (state->doc.book_count == 0
        || reference_length_bytes > USFX_WASM_SEARCH_QUERY_BYTES_MAX) {
        return 0;
    }
    uint32_t found = usfx_doc_find_reference(&state->doc, state->search_query,
        reference_length_bytes, &state->ref_book_index_value,
        &state->ref_chapter_index_value, &state->ref_verse_number_value);
    return found != 0 ? 1u : 0u;
}

USFX_WASM_EXPORT("usfx_wasm_ref_book_index")
uint32_t usfx_wasm_ref_book_index(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->ref_book_index_value == USFX_INDEX_NONE
        || state->ref_book_index_value < state->doc.book_count);
    assert(state != NULL);
    return state->ref_book_index_value;
}

USFX_WASM_EXPORT("usfx_wasm_ref_chapter_index")
uint32_t usfx_wasm_ref_chapter_index(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->ref_book_index_value == USFX_INDEX_NONE
        || state->ref_book_index_value < state->doc.book_count);
    assert(state->ref_chapter_index_value == USFX_INDEX_NONE
        || state->ref_chapter_index_value < state->doc.chapter_count);
    return state->ref_chapter_index_value;
}

USFX_WASM_EXPORT("usfx_wasm_ref_verse_number")
uint32_t usfx_wasm_ref_verse_number(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->ref_book_index_value == USFX_INDEX_NONE
        || state->ref_book_index_value < state->doc.book_count);
    assert(state->ref_verse_number_value <= UINT32_MAX);
    return state->ref_verse_number_value;
}

// The language code is recomputed on read: it is a cheap bounded scan and
// avoids a second cache that could drift after a recompile.
static void wasm_language_code_span(uint32_t *offset_out, uint32_t *length_out)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(offset_out != NULL);
    assert(length_out != NULL);
    if (!usfx_doc_language_code(&state->doc, offset_out, length_out)) {
        *offset_out = 0;
        *length_out = 0;
    }
}

USFX_WASM_EXPORT("usfx_wasm_language_code_ptr")
uint32_t usfx_wasm_language_code_ptr(void)
{
    uint32_t offset_bytes = 0;
    uint32_t length_bytes = 0;
    wasm_language_code_span(&offset_bytes, &length_bytes);
    assert(length_bytes <= USFX_WASM_POOL_BYTES_MAX);
    assert(offset_bytes <= USFX_WASM_POOL_BYTES_MAX);
    if (length_bytes == 0) {
        return 0;
    }
    return wasm_pointer(wasm_state()->doc.pool + offset_bytes);
}

USFX_WASM_EXPORT("usfx_wasm_language_code_length")
uint32_t usfx_wasm_language_code_length(void)
{
    uint32_t offset_bytes = 0;
    uint32_t length_bytes = 0;
    wasm_language_code_span(&offset_bytes, &length_bytes);
    assert(offset_bytes <= USFX_WASM_POOL_BYTES_MAX);
    assert(length_bytes <= USFX_WASM_POOL_BYTES_MAX);
    return length_bytes;
}

USFX_WASM_EXPORT("usfx_wasm_chapter_count")
uint32_t usfx_wasm_chapter_count(uint32_t book_index)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(book_index <= UINT32_MAX);
    assert(state->doc.chapter_count <= USFX_WASM_CHAPTERS_MAX);
    if (!wasm_book_exists(book_index)) {
        return 0;
    }
    return state->doc.books[book_index].chapter_count;
}

USFX_WASM_EXPORT("usfx_wasm_chapter_number")
uint32_t usfx_wasm_chapter_number(uint32_t book_index, uint32_t chapter_index)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(chapter_index <= UINT32_MAX);
    assert(state->doc.chapter_count <= USFX_WASM_CHAPTERS_MAX);
    if (!wasm_chapter_exists(book_index, chapter_index)) {
        return 0;
    }
    uint32_t chapter_offset = state->doc.books[book_index].chapter_first
        + chapter_index;
    assert(chapter_offset < state->doc.chapter_count);
    return state->doc.chapters[chapter_offset].number;
}

USFX_WASM_EXPORT("usfx_wasm_verse_count")
uint32_t usfx_wasm_verse_count(uint32_t book_index, uint32_t chapter_index)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(chapter_index <= UINT32_MAX);
    assert(state->doc.verse_count <= USFX_WASM_VERSES_MAX);
    if (!wasm_chapter_exists(book_index, chapter_index)) {
        return 0;
    }
    uint32_t chapter_offset = state->doc.books[book_index].chapter_first
        + chapter_index;
    assert(chapter_offset < state->doc.chapter_count);
    return state->doc.chapters[chapter_offset].verse_count;
}

USFX_WASM_EXPORT("usfx_wasm_render_chapter")
uint32_t usfx_wasm_render_chapter(uint32_t book_index, uint32_t chapter_index)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(USFX_WASM_HTML_BYTES_MAX > 0);
    assert(sizeof(wasm_arena.slot0.html) == USFX_WASM_HTML_BYTES_MAX);
    state->html_length_bytes = 0;
    if (!wasm_chapter_exists(book_index, chapter_index)) {
        state->diag = (usfx_diag){0};
        return USFX_WASM_STATUS_BAD_INDEX;
    }
    uint32_t length_bytes = 0;
    usfx_status status = usfx_render_html(&state->doc, book_index, chapter_index,
        wasm_html_output(), USFX_WASM_HTML_OUTPUT_BYTES_MAX, &length_bytes,
        &state->diag);
    if (status == USFX_OK) {
        state->html_length_bytes = length_bytes;
    }
    return status;
}

USFX_WASM_EXPORT("usfx_wasm_html_ptr")
uint32_t usfx_wasm_html_ptr(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(USFX_WASM_HTML_BYTES_MAX > 0);
    assert(state->html_length_bytes <= USFX_WASM_HTML_OUTPUT_BYTES_MAX);
    return wasm_pointer(wasm_html_output());
}

USFX_WASM_EXPORT("usfx_wasm_html_length")
uint32_t usfx_wasm_html_length(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->html_length_bytes <= USFX_WASM_HTML_OUTPUT_BYTES_MAX);
    assert(USFX_WASM_HTML_BYTES_MAX > 0);
    return state->html_length_bytes;
}

USFX_WASM_EXPORT("usfx_wasm_search_query_ptr")
uint32_t usfx_wasm_search_query_ptr(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(sizeof(state->search_query) == USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    assert(USFX_WASM_SEARCH_QUERY_BYTES_MAX > 0);
    return wasm_pointer(state->search_query);
}

USFX_WASM_EXPORT("usfx_wasm_search_query_capacity")
uint32_t usfx_wasm_search_query_capacity(void)
{
    assert(USFX_WASM_SEARCH_QUERY_BYTES_MAX == USFX_SEARCH_QUERY_BYTES_MAX);
    assert(USFX_WASM_SEARCH_QUERY_BYTES_MAX <= USFX_WASM_STATIC_BYTES_MAX);
    return USFX_WASM_SEARCH_QUERY_BYTES_MAX;
}

USFX_WASM_EXPORT("usfx_wasm_search")
uint32_t usfx_wasm_search(uint32_t query_length_bytes)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(sizeof(state->search_query) == USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    state->html_length_bytes = 0;
    state->search_hit_count_bytes = 0;
    state->search_truncated_flag = 0;
    state->diag = (usfx_diag){0};
    if (query_length_bytes > USFX_WASM_SEARCH_QUERY_BYTES_MAX) {
        return USFX_ERR_SEARCH_QUERY_TOO_LONG;
    }
    // The render step reads this back: search is the last writer of the
    // selected slot's query scratch, so its length belongs to the bytes there.
    state->search_query_length_bytes = query_length_bytes;
    uint32_t hit_count = 0;
    uint32_t truncated = 0;
    usfx_status status = usfx_search(&state->doc, state->search_query,
        query_length_bytes, wasm_search_hits(), USFX_WASM_SEARCH_HITS_MAX,
        &hit_count, &truncated, &state->diag);
    if (status == USFX_OK) {
        state->search_hit_count_bytes = hit_count;
        state->search_truncated_flag = truncated != 0 ? 1u : 0u;
    }
    return status;
}

USFX_WASM_EXPORT("usfx_wasm_search_hit_count")
uint32_t usfx_wasm_search_hit_count(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->search_hit_count_bytes <= USFX_WASM_SEARCH_HITS_MAX);
    assert(USFX_WASM_SEARCH_HITS_MAX > 0);
    return state->search_hit_count_bytes;
}

USFX_WASM_EXPORT("usfx_wasm_search_truncated")
uint32_t usfx_wasm_search_truncated(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->search_truncated_flag <= 1);
    assert(state->search_hit_count_bytes <= USFX_WASM_SEARCH_HITS_MAX);
    return state->search_truncated_flag;
}

USFX_WASM_EXPORT("usfx_wasm_render_search_hits")
uint32_t usfx_wasm_render_search_hits(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->search_hit_count_bytes <= USFX_WASM_SEARCH_HITS_MAX);
    // Flow assumption, per slot: route -> search -> render. Route strips any
    // @offset and leaves the clean query in that slot's scratch; search
    // overwrites those bytes with the same query and records its length; render
    // reads both back. The page offset is route's, so a hand-edited hash still
    // drives paging without leaking into the other pane.
    assert(state->search_query_length_bytes <= USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    state->html_length_bytes = 0;
    uint32_t length_bytes = 0;
    usfx_status status = usfx_render_search_hits(&state->doc,
        wasm_search_hits(), state->search_hit_count_bytes,
        state->search_truncated_flag,
        wasm_lexicon_ready_flag ? &wasm_lexicon_view : NULL,
        state->search_query, state->search_query_length_bytes,
        state->route_search_offset_value, wasm_html_output(),
        USFX_WASM_HTML_OUTPUT_BYTES_MAX, &length_bytes, &state->diag);
    if (status == USFX_OK) {
        state->html_length_bytes = length_bytes;
    }
    return status;
}

USFX_WASM_EXPORT("usfx_wasm_render_book_list")
uint32_t usfx_wasm_render_book_list(uint32_t book_index, uint32_t chapter_index)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(wasm_slot_index() < USFX_WASM_SLOT_COUNT);
    state->html_length_bytes = 0;
    uint32_t length_bytes = 0;
    usfx_status status = usfx_render_book_list(&state->doc, book_index,
        chapter_index, wasm_html_output(), USFX_WASM_HTML_OUTPUT_BYTES_MAX,
        &length_bytes, &state->diag);
    if (status == USFX_OK) {
        state->html_length_bytes = length_bytes;
    }
    return status;
}

USFX_WASM_EXPORT("usfx_wasm_render_chapter_nav")
uint32_t usfx_wasm_render_chapter_nav(uint32_t book_index,
    uint32_t chapter_index)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(USFX_WASM_HTML_OUTPUT_BYTES_MAX <= sizeof(wasm_arena.slot1.html));
    state->html_length_bytes = 0;
    if (!wasm_chapter_exists(book_index, chapter_index)) {
        state->diag = (usfx_diag){0};
        return USFX_WASM_STATUS_BAD_INDEX;
    }
    uint32_t length_bytes = 0;
    usfx_status status = usfx_render_chapter_nav(&state->doc, book_index,
        chapter_index, wasm_html_output(), USFX_WASM_HTML_OUTPUT_BYTES_MAX,
        &length_bytes, &state->diag);
    if (status == USFX_OK) {
        state->html_length_bytes = length_bytes;
    }
    return status;
}

USFX_WASM_EXPORT("usfx_wasm_nav_neighbor")
uint32_t usfx_wasm_nav_neighbor(uint32_t book_index, uint32_t chapter_index,
    int32_t delta)
{
    usfx_wasm_slot_state *state = wasm_state();
    state->nav_book_index_value = USFX_INDEX_NONE;
    state->nav_chapter_index_value = USFX_INDEX_NONE;
    if (!wasm_chapter_exists(book_index, chapter_index)
        || (delta != -1 && delta != 1)) {
        return USFX_WASM_STATUS_BAD_INDEX;
    }
    uint32_t found = 0;
    usfx_status status = usfx_nav_neighbor(&state->doc, book_index, chapter_index,
        delta, &state->nav_book_index_value, &state->nav_chapter_index_value,
        &found);
    if (status != USFX_OK) {
        state->nav_book_index_value = USFX_INDEX_NONE;
        state->nav_chapter_index_value = USFX_INDEX_NONE;
        return (uint32_t)status;
    }
    return found != 0 ? 1u : 0u;
}

USFX_WASM_EXPORT("usfx_wasm_nav_book_index")
uint32_t usfx_wasm_nav_book_index(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->nav_book_index_value == USFX_INDEX_NONE
        || state->nav_book_index_value < state->doc.book_count);
    assert(state != NULL);
    return state->nav_book_index_value;
}

USFX_WASM_EXPORT("usfx_wasm_nav_chapter_index")
uint32_t usfx_wasm_nav_chapter_index(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->nav_chapter_index_value == USFX_INDEX_NONE
        || state->nav_chapter_index_value < USFX_WASM_CHAPTERS_MAX);
    assert(state != NULL);
    return state->nav_chapter_index_value;
}

USFX_WASM_EXPORT("usfx_wasm_lexicon_ptr")
uint32_t usfx_wasm_lexicon_ptr(void)
{
    assert(sizeof(wasm_arena.lexicon) == USFX_WASM_LEXICON_BYTES_MAX);
    assert(USFX_WASM_LEXICON_BYTES_MAX > 0);
    return wasm_pointer(wasm_arena.lexicon);
}

USFX_WASM_EXPORT("usfx_wasm_lexicon_capacity")
uint32_t usfx_wasm_lexicon_capacity(void)
{
    assert(USFX_WASM_LEXICON_BYTES_MAX <= UINT32_MAX);
    assert(USFX_WASM_LEXICON_BYTES_MAX <= USFX_WASM_MEMORY_BYTES);
    return USFX_WASM_LEXICON_BYTES_MAX;
}

USFX_WASM_EXPORT("usfx_wasm_lexicon_ready")
uint32_t usfx_wasm_lexicon_ready(uint32_t length_bytes)
{
    assert(sizeof(wasm_arena.lexicon) == USFX_WASM_LEXICON_BYTES_MAX);
    wasm_lexicon_ready_flag = false;
    wasm_lexicon_view = (usfx_lexicon_view){0};
    wasm_lexicon_result = (usfx_lexicon_result){0};
    if (length_bytes == 0 || length_bytes > USFX_WASM_LEXICON_BYTES_MAX) {
        return 0;
    }
    usfx_lexicon_view view;
    if (!usfx_lexicon_blob_validate((const uint8_t *)(const void *)wasm_arena.lexicon,
            length_bytes, &view)) {
        return 0;
    }
    wasm_lexicon_view = view;
    wasm_lexicon_ready_flag = true;
    return 1;
}

USFX_WASM_EXPORT("usfx_wasm_lexicon_entry")
uint32_t usfx_wasm_lexicon_entry(uint32_t code_length_bytes)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(sizeof(state->search_query) == USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    wasm_lexicon_result = (usfx_lexicon_result){0};
    if (!wasm_lexicon_ready_flag
        || code_length_bytes > USFX_WASM_SEARCH_QUERY_BYTES_MAX) {
        return 0;
    }
    return usfx_lexicon_entry(&wasm_lexicon_view, state->search_query,
        code_length_bytes, &wasm_lexicon_result);
}

static uint32_t wasm_lexicon_span_ptr(usfx_lexicon_span span)
{
    assert(span.length_bytes == 0
        || span.offset_bytes < wasm_lexicon_view.string_pool_length_bytes);
    if (span.length_bytes == 0) {
        return 0;
    }
    return wasm_pointer(wasm_lexicon_view.string_pool + span.offset_bytes);
}

USFX_WASM_EXPORT("usfx_wasm_lexicon_primary_ptr")
uint32_t usfx_wasm_lexicon_primary_ptr(void)
{
    assert(!wasm_lexicon_ready_flag
        || wasm_lexicon_result.primary.length_bytes == 0
        || wasm_lexicon_view.string_pool != NULL);
    return wasm_lexicon_span_ptr(wasm_lexicon_result.primary);
}

USFX_WASM_EXPORT("usfx_wasm_lexicon_primary_length")
uint32_t usfx_wasm_lexicon_primary_length(void)
{
    assert(wasm_lexicon_result.primary.length_bytes
        <= wasm_lexicon_view.string_pool_length_bytes
        || wasm_lexicon_result.primary.length_bytes == 0);
    return wasm_lexicon_result.primary.length_bytes;
}

USFX_WASM_EXPORT("usfx_wasm_lexicon_scholarly_ptr")
uint32_t usfx_wasm_lexicon_scholarly_ptr(void)
{
    assert(!wasm_lexicon_ready_flag
        || wasm_lexicon_result.scholarly.length_bytes == 0
        || wasm_lexicon_view.string_pool != NULL);
    return wasm_lexicon_span_ptr(wasm_lexicon_result.scholarly);
}

USFX_WASM_EXPORT("usfx_wasm_lexicon_scholarly_length")
uint32_t usfx_wasm_lexicon_scholarly_length(void)
{
    assert(wasm_lexicon_result.scholarly.length_bytes
        <= wasm_lexicon_view.string_pool_length_bytes
        || wasm_lexicon_result.scholarly.length_bytes == 0);
    return wasm_lexicon_result.scholarly.length_bytes;
}

USFX_WASM_EXPORT("usfx_wasm_popup_scratch_ptr")
uint32_t usfx_wasm_popup_scratch_ptr(void)
{
    assert(sizeof(wasm_popup_scratch) == USFX_WASM_POPUP_SCRATCH_BYTES_MAX);
    assert(USFX_WASM_POPUP_SCRATCH_BYTES_MAX <= USFX_WASM_STATIC_BYTES_MAX);
    return wasm_pointer(wasm_popup_scratch);
}

USFX_WASM_EXPORT("usfx_wasm_popup_scratch_capacity")
uint32_t usfx_wasm_popup_scratch_capacity(void)
{
    assert(USFX_WASM_POPUP_SCRATCH_BYTES_MAX <= USFX_WASM_STATIC_BYTES_MAX);
    assert(USFX_WASM_POPUP_SCRATCH_BYTES_MAX > 0);
    return USFX_WASM_POPUP_SCRATCH_BYTES_MAX;
}

USFX_WASM_EXPORT("usfx_wasm_render_lexicon_popup")
uint32_t usfx_wasm_render_lexicon_popup(uint32_t code_length_bytes,
    uint32_t word_length_bytes, uint32_t lemma_length_bytes)
{
    assert(sizeof(wasm_popup_scratch) == USFX_WASM_POPUP_SCRATCH_BYTES_MAX);
    assert(USFX_WASM_HTML_OUTPUT_BYTES_MAX > 0);
    usfx_wasm_slot_state *state = wasm_state();
    state->html_length_bytes = 0;
    // JS stages the three spans back to back; a combined length above the cap
    // is a data error, so report BAD_INDEX instead of reading past the scratch.
    uint64_t total_bytes = (uint64_t)code_length_bytes + word_length_bytes
        + lemma_length_bytes;
    if (total_bytes > USFX_WASM_POPUP_SCRATCH_BYTES_MAX) {
        return USFX_WASM_STATUS_BAD_INDEX;
    }
    uint32_t code_offset = 0;
    uint32_t word_offset = code_length_bytes;
    uint32_t lemma_offset = code_length_bytes + word_length_bytes;
    assert(lemma_offset <= USFX_WASM_POPUP_SCRATCH_BYTES_MAX);
    assert(lemma_offset + lemma_length_bytes <= USFX_WASM_POPUP_SCRATCH_BYTES_MAX);
    uint32_t length_bytes = 0;
    usfx_status status = usfx_render_lexicon_popup(
        wasm_lexicon_ready_flag ? &wasm_lexicon_view : NULL,
        wasm_popup_scratch + code_offset, code_length_bytes,
        wasm_popup_scratch + word_offset, word_length_bytes,
        wasm_popup_scratch + lemma_offset, lemma_length_bytes,
        wasm_html_output(), USFX_WASM_HTML_OUTPUT_BYTES_MAX, &length_bytes,
        &state->diag);
    if (status == USFX_OK) {
        state->html_length_bytes = length_bytes;
    }
    return status;
}

USFX_WASM_EXPORT("usfx_wasm_route")
uint32_t usfx_wasm_route(uint32_t hash_length_bytes)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(sizeof(state->search_query) == USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    assert(USFX_WASM_SEARCH_QUERY_BYTES_MAX == USFX_SEARCH_QUERY_BYTES_MAX);
    state->route_book_index_value = 0;
    state->route_chapter_index_value = 0;
    state->route_verse_number_value = 0;
    state->route_query_offset_value = 0;
    state->route_query_length_value = 0;
    state->route_search_offset_value = 0;
    if (hash_length_bytes > USFX_WASM_SEARCH_QUERY_BYTES_MAX) {
        return USFX_WASM_STATUS_BAD_INDEX;
    }
    uint32_t query_offset = 0;
    uint32_t query_length = 0;
    uint32_t search_offset = 0;
    uint32_t kind = (uint32_t)usfx_route(&state->doc, state->search_query,
        hash_length_bytes, &state->route_book_index_value,
        &state->route_chapter_index_value, &state->route_verse_number_value,
        &query_offset, &query_length, &search_offset);
    assert(query_offset <= USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    assert(query_length <= USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    state->route_query_offset_value = query_offset;
    state->route_query_length_value = query_length;
    state->route_search_offset_value = search_offset;
    return kind;
}

USFX_WASM_EXPORT("usfx_wasm_route_book_index")
uint32_t usfx_wasm_route_book_index(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->route_book_index_value < state->doc.book_count
        || state->route_book_index_value == 0);
    assert(state != NULL);
    return state->route_book_index_value;
}

USFX_WASM_EXPORT("usfx_wasm_route_chapter_index")
uint32_t usfx_wasm_route_chapter_index(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->route_chapter_index_value < USFX_WASM_CHAPTERS_MAX
        || state->route_chapter_index_value == 0);
    assert(state != NULL);
    return state->route_chapter_index_value;
}

USFX_WASM_EXPORT("usfx_wasm_route_verse_number")
uint32_t usfx_wasm_route_verse_number(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->route_verse_number_value == 0
        || state->route_book_index_value < state->doc.book_count);
    assert(state->route_verse_number_value <= UINT32_MAX);
    return state->route_verse_number_value;
}

USFX_WASM_EXPORT("usfx_wasm_route_query_ptr")
uint32_t usfx_wasm_route_query_ptr(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->route_query_offset_value <= USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    if (state->route_query_length_value == 0) {
        return 0;
    }
    return wasm_pointer(state->search_query + state->route_query_offset_value);
}

USFX_WASM_EXPORT("usfx_wasm_route_query_length")
uint32_t usfx_wasm_route_query_length(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->route_query_length_value <= USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    assert(state != NULL);
    return state->route_query_length_value;
}

USFX_WASM_EXPORT("usfx_wasm_route_search_offset")
uint32_t usfx_wasm_route_search_offset(void)
{
    usfx_wasm_slot_state *state = wasm_state();
    assert(state->route_search_offset_value <= UINT32_MAX);
    assert(state->route_search_offset_value == 0
        || state->route_query_length_value <= USFX_WASM_SEARCH_QUERY_BYTES_MAX);
    return state->route_search_offset_value;
}
