// usfx_wasm.h — fixed arena and C ABI for the wasm32-freestanding module.
//
// This header is only used by src/wasm_main.c and the native layout test. It is
// not part of the public C API in usfx.h; the wasm module is an embedder-facing
// adapter over the same library.
//
// The arena is one fixed object: a single shared input buffer at the top, FOUR
// document slots, and one lexicon. No growth, no allocation, no libc. The input
// bytes copied by JS are separate from the compiled document, so a failed or
// repeated compile cannot corrupt previously rendered data. Slots share the
// input upload area because only one document is compiled at a time; each slot
// keeps its own records, pool, index and HTML. The lexicon and the small word
// popup scratch are global too: every slot uses the same validated definitions
// and the same staging bytes for a popup fragment.
//
// Slot table: 0 = eng-web (WEB full Bible, OT default), 1 = grcbyz (Greek NT),
// 2 = eng-kjv2006 (KJV full Bible with Strong's numbers, NT default),
// 3 = hboMT (Strong's-tagged Hebrew OT from STEP Bible's TAHOT data).
//
// SELECTED-SLOT RULE: every document-aware export reads the slot chosen by
// usfx_wasm_select_slot. The page keeps slot 0 selected for route, book-list,
// and chapter-nav calls; it selects a pane's slot before rendering that pane.
// An invalid select leaves the current selection unchanged.
//
// SPDX-License-Identifier: MIT

#ifndef USFX_WASM_H
#define USFX_WASM_H

#include <stdint.h>

#define USFX_WASM_ABI_VERSION 1u
#define USFX_WASM_SLOT_COUNT 4u
#define USFX_WASM_SLOT0 0u
#define USFX_WASM_SLOT1 1u
#define USFX_WASM_SLOT2 2u
#define USFX_WASM_SLOT3 3u

// Slot 0 keeps the full-Bible sizing measured from eng-webbe/eng-web
// (docs/m4_wasm.md): 19.0 MiB input, 3.08M records, 29.9 MiB pool, 650 KiB
// index, 110 KiB max chapter render. Each region carries roughly 30% headroom.
#define USFX_WASM_INPUT_BYTES_MAX 25165824u
#define USFX_WASM_RECORDS_MAX (4u * 1024u * 1024u)
#define USFX_WASM_POOL_BYTES_MAX (40u * 1024u * 1024u)
#define USFX_WASM_BOOKS_MAX 256u
#define USFX_WASM_CHAPTERS_MAX 4096u
#define USFX_WASM_VERSES_MAX 65536u

// Slot 3 is sized from the real Hebrew fixture (test_compile_hebrew_fixture
// prints the basis): 11,509,359 input / 1,388,312 records / 16,073,744 pool /
// 39 books / 929 chapters / 23,261 verses. Each cap below is >= 2x measured.
// All four documents share USFX_WASM_INPUT_BYTES_MAX during upload.
#define USFX_WASM_SLOT3_RECORDS_MAX 3145728u
#define USFX_WASM_SLOT3_POOL_BYTES_MAX (32u * 1024u * 1024u)
#define USFX_WASM_SLOT3_BOOKS_MAX 64u
#define USFX_WASM_SLOT3_CHAPTERS_MAX 2048u
#define USFX_WASM_SLOT3_VERSES_MAX 65536u

// Slot 2 reuses the slot 0 region sizes: the KJV has 66 protocanonical books,
// fewer than eng-web's 83, so the full-Bible caps are safe without a new table.
// Slot 1 is sized for a Strong's-tagged Greek NT. Measured on grcsbl:
// 649,225 records / 7.17 MB pool / 32 books / 265 chapters / 7,939 verses /
// 5.07 MB input. Every cap below is at least twice its measurement.
#define USFX_WASM_SLOT1_RECORDS_MAX 1572864u
#define USFX_WASM_SLOT1_POOL_BYTES_MAX (16u * 1024u * 1024u)
#define USFX_WASM_SLOT1_BOOKS_MAX 64u
#define USFX_WASM_SLOT1_CHAPTERS_MAX 512u
#define USFX_WASM_SLOT1_VERSES_MAX 16384u

// Each slot owns its HTML region, so rendering a second pane cannot clobber
// the first pane's fragment before the page has read it. The hit array remains
// the first USFX_WASM_SEARCH_HITS_BYTES of that region.
#define USFX_WASM_HTML_BYTES_MAX (1u * 1024u * 1024u)
// Four fixed-span tables plus flattened text, shared by both slots. The
// measured Phase A estimate is ~4.22 MiB; 8 MiB leaves source-growth room.
#define USFX_WASM_LEXICON_BYTES_MAX (8u * 1024u * 1024u)

#define USFX_WASM_STACK_BYTES (256u * 1024u)
#define USFX_WASM_STATIC_BYTES_MAX (64u * 1024u)

// M5 search storage. The query is a static input area inside each slot's state,
// shared transient scratch for search text, raw-code lookup, and reference
// resolution. Hits occupy the first USFX_WASM_SEARCH_HITS_BYTES of the SELECTED
// slot's HTML region; fragment output starts after that prefix.
#define USFX_WASM_SEARCH_QUERY_BYTES_MAX 64u
#define USFX_WASM_SEARCH_HITS_MAX 1024u
#define USFX_WASM_SEARCH_HITS_BYTES 192512u
#define USFX_WASM_HTML_OUTPUT_BYTES_MAX \
    (USFX_WASM_HTML_BYTES_MAX - USFX_WASM_SEARCH_HITS_BYTES)

// Slot 0 regions: 33,554,432 + 41,943,040 + 7,168 + 114,688
//   + 1,048,576 + 1,048,576 = 77,716,480
// Slot 1 regions: 12,582,912 + 16,777,216 + 1,792 + 14,336
//   + 262,144 + 1,048,576 = 30,686,976
// Slot 2 regions: same as slot 0 = 77,716,480
// Slot 3 regions: 25,165,824 + 33,554,432 + 1,792 + 57,344
//   + 1,048,576 + 1,048,576 = 60,876,544
// Shared input: 25,165,824; lexicon: 8,388,608. Total = 280,550,912 bytes
// (267.55 MiB).
#define USFX_WASM_ARENA_BYTES 280550912u
#define USFX_WASM_MEMORY_BYTES (280u * 1024u * 1024u)

// The word popup stages [code][word][lemma] in one global static area; a small
// fixed cap keeps the C ABI independent of any document or selected slot.
#define USFX_WASM_POPUP_SCRATCH_BYTES_MAX 256u

// Returned by usfx_wasm_render_chapter for an index that cannot be valid, and
// by usfx_wasm_select_slot for a slot outside 0..3. It is intentionally outside
// the usfx_status range; the JS boundary checks it.
#define USFX_WASM_STATUS_BAD_INDEX 0xFFFFFFFFu

// Declarations. Every definition in src/wasm_main.c is annotated with
// __attribute__((export_name("..."))) so only this surface is exported.
uint32_t usfx_wasm_init(void);
uint32_t usfx_wasm_arena_bytes(void);
uint32_t usfx_wasm_memory_bytes(void);

// 0, 1, 2 or 3 selects the slot every later document-aware call operates on.
// Returns the selected slot on success; an out-of-range value leaves selection
// intact.
uint32_t usfx_wasm_select_slot(uint32_t slot);

// Which testament a raw three-letter book code belongs to. The code is packed
// into the low 24 bits as first | second << 8 | third << 16 (so "MAT" is
// 0x54414D); high bits must be zero. Returns 0 = Old Testament, 1 = New
// Testament, 2 = other (front matter, deuterocanon, unknown or malformed).
// The decision lives here so the page only executes it.
uint32_t usfx_wasm_code_testament(uint32_t code);

// One shared upload area at the top of the arena: select a slot, copy its
// document here, then compile into that slot's own regions.
uint32_t usfx_wasm_input_ptr(void);
uint32_t usfx_wasm_input_capacity(void);
uint32_t usfx_wasm_compile(uint32_t length_bytes);

uint32_t usfx_wasm_diag_line(void);
uint32_t usfx_wasm_diag_column(void);
uint32_t usfx_wasm_diag_byte_offset(void);
uint32_t usfx_wasm_diag_element(void);

uint32_t usfx_wasm_status_string_ptr(uint32_t status);
uint32_t usfx_wasm_status_string_length(uint32_t status);
uint32_t usfx_wasm_element_name_ptr(uint32_t element);
uint32_t usfx_wasm_element_name_length(uint32_t element);

uint32_t usfx_wasm_book_count(void);
uint32_t usfx_wasm_book_id(uint32_t book_index);
uint32_t usfx_wasm_book_code_ptr(uint32_t book_index);
uint32_t usfx_wasm_book_code_length(uint32_t book_index);

uint32_t usfx_wasm_chapter_count(uint32_t book_index);
uint32_t usfx_wasm_chapter_number(uint32_t book_index, uint32_t chapter_index);
uint32_t usfx_wasm_verse_count(uint32_t book_index, uint32_t chapter_index);
// Finds a book by raw code in the selected slot's 64-byte query scratch;
// BAD_INDEX when missing, when the document is not compiled, or when the
// length exceeds that region. The scratch is transient and also used by search.
uint32_t usfx_wasm_book_index_of_code(uint32_t code_length_bytes);

// Resolves CODE.CHAPTER[.VERSE] against the SELECTED slot from the same query
// scratch. Returns 1 on a hit and 0 on a miss; on 0 the three accessors expose
// USFX_INDEX_NONE / USFX_INDEX_NONE / 0. The statics are only meaningful after
// a 1 return. Oversized input and an uncompiled document are misses too.
uint32_t usfx_wasm_find_reference(uint32_t reference_length_bytes);
uint32_t usfx_wasm_ref_book_index(void);
uint32_t usfx_wasm_ref_chapter_index(void);
uint32_t usfx_wasm_ref_verse_number(void);

// Identity of the selected document, from its first <languageCode> text span.
// Both accessors return 0 when the document has no language code (or no doc).
uint32_t usfx_wasm_language_code_ptr(void);
uint32_t usfx_wasm_language_code_length(void);

uint32_t usfx_wasm_render_chapter(uint32_t book_index, uint32_t chapter_index);
uint32_t usfx_wasm_html_ptr(void);
uint32_t usfx_wasm_html_length(void);

// The query scratch lives in the selected slot's state; JS writes the query
// after choosing the slot that will consume it.
uint32_t usfx_wasm_search_query_ptr(void);
uint32_t usfx_wasm_search_query_capacity(void);
uint32_t usfx_wasm_search(uint32_t query_length_bytes);
uint32_t usfx_wasm_search_hit_count(void);
uint32_t usfx_wasm_search_truncated(void);
uint32_t usfx_wasm_render_search_hits(void);
// chapter_index is within the selected book; USFX_INDEX_NONE highlights none.
uint32_t usfx_wasm_render_book_list(uint32_t book_index, uint32_t chapter_index);
uint32_t usfx_wasm_render_chapter_nav(uint32_t book_index,
    uint32_t chapter_index);
uint32_t usfx_wasm_nav_neighbor(uint32_t book_index, uint32_t chapter_index,
    int32_t delta);
uint32_t usfx_wasm_nav_book_index(void);
uint32_t usfx_wasm_nav_chapter_index(void);

// The validated lexicon view is global and independent of the selected slot;
// usfx_wasm_lexicon_entry still reads the CODE from that slot's query scratch.
uint32_t usfx_wasm_lexicon_ptr(void);
uint32_t usfx_wasm_lexicon_capacity(void);
uint32_t usfx_wasm_lexicon_ready(uint32_t length_bytes);
uint32_t usfx_wasm_lexicon_entry(uint32_t code_length_bytes);
uint32_t usfx_wasm_lexicon_primary_ptr(void);
uint32_t usfx_wasm_lexicon_primary_length(void);
uint32_t usfx_wasm_lexicon_scholarly_ptr(void);
uint32_t usfx_wasm_lexicon_scholarly_length(void);

// The popup scratch is global: JS stages contiguous [code][word][lemma] bytes
// there and passes the three lengths to the renderer. A combined length above
// USFX_WASM_POPUP_SCRATCH_BYTES_MAX returns BAD_INDEX without touching HTML.
uint32_t usfx_wasm_popup_scratch_ptr(void);
uint32_t usfx_wasm_popup_scratch_capacity(void);
uint32_t usfx_wasm_render_lexicon_popup(uint32_t code_length_bytes,
    uint32_t word_length_bytes, uint32_t lemma_length_bytes);

// Hash routing uses the SELECTED slot's document and query scratch; the query
// accessors alias that scratch. BAD_INDEX means the hash was too large for the
// scratch or the route could not be represented.
uint32_t usfx_wasm_route(uint32_t hash_length_bytes);
uint32_t usfx_wasm_route_book_index(void);
uint32_t usfx_wasm_route_chapter_index(void);
uint32_t usfx_wasm_route_verse_number(void);
uint32_t usfx_wasm_route_query_ptr(void);
uint32_t usfx_wasm_route_query_length(void);
// Zero unless the routed SEARCH hash carried a trailing "@<digits>" page offset.
uint32_t usfx_wasm_route_search_offset(void);

#endif // USFX_WASM_H
