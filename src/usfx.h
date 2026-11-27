// usfx.h — public API for the usfx library: a zero-dependency, zero-allocation
// reader for Unified Scripture Format XML (USFX), https://ebible.org/usfx/.
//
// SPDX-License-Identifier: MIT
//
// CONTRACT (stable across milestones; changes require orchestrator review):
//
//   1. The library performs no dynamic allocation. All memory is
//      caller-provided or fixed-size static storage inside the library.
//   2. The library never mutates the input buffer.
//   3. The input must be valid UTF-8 and must satisfy the USFX XML subset
//      described below. Anything else is a hard error (fail fast).
//   4. Programmer errors (NULL handlers, bad lengths) assert and crash.
//      Data errors (malformed input, unknown names, limits exceeded) return a
//      usfx_status code and fill the optional usfx_diag out-parameter.
//   5. All sizes, offsets, counts, and limits are uint32_t. USFX documents are
//      bounded by USFX_INPUT_BYTES_MAX; anything larger is an error.
//   6. usfx_parse and usfx_compile are single-call, synchronous, and NOT
//      reentrant: they use fixed static scratch storage, so one parse runs at
//      a time per process and handlers must not call back into the library.
//
// SIZING NOTE for buffer allocation: attribute blobs and text headers mean the
// pool for a real whole-Bible document runs to roughly 1.5x the input size, and
// the record array to roughly one record per event. Size caller buffers from
// the input size with headroom; there is no library-side maximum.
//
// THE USFX XML SUBSET WE ACCEPT:
//
//   - An optional XML declaration (UTF-8 only). A DOCTYPE is an error.
//   - XML comments anywhere between tags (skipped, reported via on_comment).
//   - Processing instructions other than the XML declaration are errors.
//   - Element and attribute names come from the fixed USFX vocabulary in the
//     usfx_element and usfx_attribute enums below; anything else is an error.
//   - On the ROOT element only, namespace declarations and schema-location
//     attributes (xmlns, xmlns:*, xsi:*) are skipped. Elsewhere they are
//     errors. Elements are unprefixed; namespaced element names are errors.
//   - Attributes are entity-encoded as in the source; the on_element_start
//     callback receives raw (undecoded) attribute value spans. Use
//     usfx_entity_decode to decode them.
//   - Text events are entity-decoded. Runs without entities are zero-copy
//     spans into the input; runs containing entities are decoded into library
//     scratch storage bounded by USFX_TEXT_BYTES_MAX, and longer runs are the
//     USFX_ERR_TEXT_OVERFLOW error. CDATA sections are text events (literal,
//     already "decoded", zero-copy).
//   - Character-style elements nest (e.g. qt inside nd). Nesting depth is
//     bounded by USFX_DEPTH_MAX.
//   - Empty elements may be self-closed (<c id="5"/>); c and v carry their
//     number in the id attribute and may be empty.
//
// EVENT ORDER: events strictly follow document order. on_element_start is
// followed by that element's text/child events and then on_element_end. The
// callback list must stay valid for the whole parse. When on_event_position is
// non-NULL it fires immediately before each event with the position of the
// event's first byte; it does not extend any span's lifetime.

#ifndef USFX_H
#define USFX_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// Limits. Asserted against each other where they relate; see tags.c.
// ---------------------------------------------------------------------------

// Hard ceiling on the nesting depth of elements. Haiola (the reference
// implementation) guesses 32; real data stays far below this.
#define USFX_DEPTH_MAX 64

// Maximum attributes on one element. The busiest real element is <w> with
// eight named attributes; anything above this is not USFX.
#define USFX_ATTRS_MAX 16

// Maximum bytes in one element or attribute name. The longest USFX element
// name is "optionalLineBreak" (17 bytes); the xsi attribute set is handled
// specially and does not use this table.
#define USFX_NAME_BYTES_MAX 32

// Maximum decoded bytes for one text run that contains entities. Plain runs
// are zero-copy and unbounded (up to input size). Paragraph text between tags
// is at most a few KiB in practice.
#define USFX_TEXT_BYTES_MAX 16384

// Maximum input size for one parse call. A whole-Bible USFX file is a few MiB.
#define USFX_INPUT_BYTES_MAX (512u * 1024u * 1024u)

// ---------------------------------------------------------------------------
// Status codes. Zero is success; every failure is a data error with a reason.
// ---------------------------------------------------------------------------

typedef enum usfx_status {
    USFX_OK = 0,
    USFX_ERR_INPUT_EMPTY = 1,        // zero-length input
    USFX_ERR_INPUT_TOO_LARGE = 2,    // input exceeds USFX_INPUT_BYTES_MAX
    USFX_ERR_INPUT_NOT_UTF8 = 3,     // declaration claims an encoding other than UTF-8
    USFX_ERR_BAD_DECL = 4,           // malformed XML declaration
    USFX_ERR_BAD_DOCTYPE = 5,        // DOCTYPE is not allowed in USFX
    USFX_ERR_BAD_PI = 6,             // processing instruction other than the declaration
    USFX_ERR_BAD_COMMENT = 7,        // unterminated comment
    USFX_ERR_BAD_CDATA = 8,          // unterminated CDATA section
    USFX_ERR_BAD_TAG = 9,            // malformed tag syntax after '<'
    USFX_ERR_UNKNOWN_ELEMENT = 10,   // element name outside the USFX vocabulary
    USFX_ERR_UNKNOWN_ATTRIBUTE = 11, // attribute name outside the USFX vocabulary
    USFX_ERR_BAD_ATTR = 12,          // malformed attribute syntax
    USFX_ERR_ATTR_OVERFLOW = 13,     // more attributes than USFX_ATTRS_MAX
    USFX_ERR_ATTR_DUPLICATE = 14,    // same attribute name twice on one element
    USFX_ERR_BAD_ENTITY = 15,        // malformed or unknown entity reference
    USFX_ERR_ENTITY_RANGE = 16,      // numeric entity outside the Unicode range
    USFX_ERR_TEXT_OVERFLOW = 17,     // entity-decoded text run exceeds USFX_TEXT_BYTES_MAX
    USFX_ERR_DEPTH = 18,             // element nesting exceeds USFX_DEPTH_MAX
    USFX_ERR_NESTING = 19,           // close tag does not match the open element
    USFX_ERR_TRUNCATED = 20,         // input ended inside a tag, comment, or text structure
    USFX_ERR_BAD_TEXT = 21,          // bare '<' or ']]>' inside text content
    USFX_ERR_UNSUPPORTED = 22,       // call not yet implemented (milestone scaffolding)

    // M2 compiler errors. Appended rather than inserted so every M1 code keeps
    // its value. Buffer errors name the one buffer that ran out; structural
    // errors name the rule the document broke.
    USFX_ERR_RECORD_OVERFLOW = 23,   // records buffer cannot hold the next record
    USFX_ERR_POOL_OVERFLOW = 24,     // pool buffer cannot hold the next blob
    USFX_ERR_BOOK_OVERFLOW = 25,     // books index buffer is full
    USFX_ERR_CHAPTER_OVERFLOW = 26,  // chapters index buffer is full
    USFX_ERR_VERSE_OVERFLOW = 27,    // verses index buffer is full
    USFX_ERR_ROOT_ELEMENT = 28,      // document element is not <usfx>
    USFX_ERR_BOOK_CONTEXT = 29,      // <book> nested, or not a child of <usfx>
    USFX_ERR_BOOK_CODE = 30,         // <book> has no usable id attribute
    USFX_ERR_CHAPTER_CONTEXT = 31,   // <c>/<cp> outside an open <book>
    USFX_ERR_CHAPTER_NUMBER = 32,    // chapter id is not a plain decimal number
    USFX_ERR_VERSE_CONTEXT = 33,     // <v> outside an open chapter
    USFX_ERR_VERSE_NUMBER = 34,      // verse id is neither N nor N-M

    // M3 renderer errors. Output overflow is per format so a caller can tell
    // which buffer to grow; attribute failure means one raw value exceeded the
    // renderer scratch (see the M3 section).
    USFX_ERR_HTML_OVERFLOW = 35,     // HTML output buffer too small
    USFX_ERR_USFM_OVERFLOW = 36,     // USFM output buffer too small
    USFX_ERR_RENDER_ATTRIBUTE = 37,  // an attribute cannot be decoded or is too long

    // M5 search limits. A miss is USFX_OK with zero hits; these are the two
    // ways a search can fail before it has an answer.
    USFX_ERR_SEARCH_QUERY_TOO_LONG = 38,  // query exceeds USFX_SEARCH_QUERY_BYTES_MAX
    USFX_ERR_SEARCH_VERSE_OVERFLOW = 39,  // normalized verse text exceeds the search buffer
} usfx_status;

// Human-readable description of a status code. Never NULL.
const char *usfx_status_string(uint32_t status);

// ---------------------------------------------------------------------------
// Diagnostics: where a data error happened. Line and column are 1-based;
// element is a usfx_element id (USFX_ELEMENT_NONE when not applicable).
// ---------------------------------------------------------------------------

// Renderer diagnostics reuse this struct: line and column are 0 and byte_offset
// carries a 0-based record index instead of an input byte offset.
typedef struct usfx_diag {
    uint32_t line;        // 1-based line of a parse/compile failure; 0 for renders
    uint32_t column;      // 1-based byte column; 0 for renders
    uint32_t byte_offset; // parse/compile byte offset; render record index
    uint32_t element;     // element involved, or USFX_ELEMENT_NONE
} usfx_diag;

// ---------------------------------------------------------------------------
// Names. The vocabulary is closed: every element and attribute name maps to a
// fixed small integer, taken from the official USFX schema
// (https://ebible.org/usfx.xsd: 115 element names, 26 attribute names).
// IDs are consecutive and sorted alphabetically; they FREEZE at the first
// external release. USFX_ELEMENT_NONE / USFX_ATTRIBUTE_NONE is zero:
// "not applicable".
// ---------------------------------------------------------------------------

typedef enum usfx_element {
    USFX_ELEMENT_NONE = 0,
    USFX_ELEMENT_ADD = 1,
    USFX_ELEMENT_B = 2,
    USFX_ELEMENT_BD = 3,
    USFX_ELEMENT_BDIT = 4,
    USFX_ELEMENT_BK = 5,
    USFX_ELEMENT_BOOK = 6,
    USFX_ELEMENT_C = 7,
    USFX_ELEMENT_CA = 8,
    USFX_ELEMENT_CAPTION = 9,
    USFX_ELEMENT_CATALOG = 10,
    USFX_ELEMENT_CHAR = 11,
    USFX_ELEMENT_CL = 12,
    USFX_ELEMENT_COPYRIGHT = 13,
    USFX_ELEMENT_CP = 14,
    USFX_ELEMENT_CS = 15,
    USFX_ELEMENT_D = 16,
    USFX_ELEMENT_DA = 17,
    USFX_ELEMENT_DC = 18,
    USFX_ELEMENT_DESCRIPTION = 19,
    USFX_ELEMENT_EF = 20,
    USFX_ELEMENT_EM = 21,
    USFX_ELEMENT_EX = 22,
    USFX_ELEMENT_F = 23,
    USFX_ELEMENT_FDC = 24,
    USFX_ELEMENT_FIG = 25,
    USFX_ELEMENT_FK = 26,
    USFX_ELEMENT_FL = 27,
    USFX_ELEMENT_FM = 28,
    USFX_ELEMENT_FP = 29,
    USFX_ELEMENT_FQ = 30,
    USFX_ELEMENT_FQA = 31,
    USFX_ELEMENT_FR = 32,
    USFX_ELEMENT_FS = 33,
    USFX_ELEMENT_FT = 34,
    USFX_ELEMENT_FV = 35,
    USFX_ELEMENT_FW = 36,
    USFX_ELEMENT_GENERATED = 37,
    USFX_ELEMENT_GW = 38,
    USFX_ELEMENT_H = 39,
    USFX_ELEMENT_ID = 40,
    USFX_ELEMENT_IDE = 41,
    USFX_ELEMENT_IOR = 42,
    USFX_ELEMENT_IT = 43,
    USFX_ELEMENT_JMP = 44,
    USFX_ELEMENT_K = 45,
    USFX_ELEMENT_LANGUAGECODE = 46,
    USFX_ELEMENT_LOCATION = 47,
    USFX_ELEMENT_MILESTONE = 48,
    USFX_ELEMENT_MS = 49,
    USFX_ELEMENT_MT = 50,
    USFX_ELEMENT_ND = 51,
    USFX_ELEMENT_NDX = 52,
    USFX_ELEMENT_NO = 53,
    USFX_ELEMENT_OPTIONALLINEBREAK = 54,
    USFX_ELEMENT_ORD = 55,
    USFX_ELEMENT_P = 56,
    USFX_ELEMENT_PARA = 57,
    USFX_ELEMENT_PERIPH = 58,
    USFX_ELEMENT_PN = 59,
    USFX_ELEMENT_Q = 60,
    USFX_ELEMENT_QAC = 61,
    USFX_ELEMENT_QD = 62,
    USFX_ELEMENT_QS = 63,
    USFX_ELEMENT_QT = 64,
    USFX_ELEMENT_QUOTEEND = 65,
    USFX_ELEMENT_QUOTEREMIND = 66,
    USFX_ELEMENT_QUOTESTART = 67,
    USFX_ELEMENT_RB = 68,
    USFX_ELEMENT_REF = 69,
    USFX_ELEMENT_REFERENCE = 70,
    USFX_ELEMENT_REM = 71,
    USFX_ELEMENT_RQ = 72,
    USFX_ELEMENT_S = 73,
    USFX_ELEMENT_SC = 74,
    USFX_ELEMENT_SECTIONBOUNDARY = 75,
    USFX_ELEMENT_SIDEBAR = 76,
    USFX_ELEMENT_SIG = 77,
    USFX_ELEMENT_SIZE = 78,
    USFX_ELEMENT_SLS = 79,
    USFX_ELEMENT_SUP = 80,
    USFX_ELEMENT_TABLE = 81,
    USFX_ELEMENT_TC = 82,
    USFX_ELEMENT_TCR = 83,
    USFX_ELEMENT_TH = 84,
    USFX_ELEMENT_THR = 85,
    USFX_ELEMENT_TL = 86,
    USFX_ELEMENT_TOC = 87,
    USFX_ELEMENT_TOCA = 88,
    USFX_ELEMENT_TR = 89,
    USFX_ELEMENT_USFM = 90,
    USFX_ELEMENT_USFX = 91,
    USFX_ELEMENT_V = 92,
    USFX_ELEMENT_VA = 93,
    USFX_ELEMENT_VE = 94,
    USFX_ELEMENT_VP = 95,
    USFX_ELEMENT_W = 96,
    USFX_ELEMENT_WA = 97,
    USFX_ELEMENT_WG = 98,
    USFX_ELEMENT_WH = 99,
    USFX_ELEMENT_WJ = 100,
    USFX_ELEMENT_WR = 101,
    USFX_ELEMENT_WTP = 102,
    USFX_ELEMENT_X = 103,
    USFX_ELEMENT_XDC = 104,
    USFX_ELEMENT_XK = 105,
    USFX_ELEMENT_XNT = 106,
    USFX_ELEMENT_XO = 107,
    USFX_ELEMENT_XOT = 108,
    USFX_ELEMENT_XQ = 109,
    USFX_ELEMENT_XT = 110,
    USFX_ELEMENT_XTA = 111,
    USFX_ELEMENT_ZCB = 112,
    USFX_ELEMENT_ZCG = 113,
    USFX_ELEMENT_ZCR = 114,
    USFX_ELEMENT_ZCY = 115,
    USFX_ELEMENT_COUNT = 116,
} usfx_element;

typedef enum usfx_attribute {
    USFX_ATTRIBUTE_NONE = 0,
    USFX_ATTRIBUTE_ATTRIBUTE = 1,
    USFX_ATTRIBUTE_BCV = 2,
    USFX_ATTRIBUTE_CALLER = 3,
    USFX_ATTRIBUTE_CHARSET = 4,
    USFX_ATTRIBUTE_GLOSS = 5,
    USFX_ATTRIBUTE_ID = 6,
    USFX_ATTRIBUTE_L = 7,
    USFX_ATTRIBUTE_LEMMA = 8,
    USFX_ATTRIBUTE_LEVEL = 9,
    USFX_ATTRIBUTE_LINK_HREF = 10,
    USFX_ATTRIBUTE_LINK_ID = 11,
    USFX_ATTRIBUTE_LINK_TITLE = 12,
    USFX_ATTRIBUTE_M = 13,
    USFX_ATTRIBUTE_PLURAL = 14,
    USFX_ATTRIBUTE_ROOT = 15,
    USFX_ATTRIBUTE_S = 16,
    USFX_ATTRIBUTE_SFM = 17,
    USFX_ATTRIBUTE_SRC = 18,
    USFX_ATTRIBUTE_SRCLOC = 19,
    USFX_ATTRIBUTE_STRONG = 20,
    USFX_ATTRIBUTE_STYLE = 21,
    USFX_ATTRIBUTE_TGT = 22,
    USFX_ATTRIBUTE_VP = 23,
    USFX_ATTRIBUTE_WEB = 24,
    USFX_ATTRIBUTE_WHO = 25,
    USFX_ATTRIBUTE_X_MORPH = 26,
    USFX_ATTRIBUTE_COUNT = 27,
} usfx_attribute;

// Map a raw name to its vocabulary id, or USFX_ELEMENT_NONE / USFX_ATTRIBUTE_NONE
// when the name is unknown. names must name_length bytes long; the span does
// not need to be NUL-terminated.
uint32_t usfx_element_lookup(const char *name_bytes, uint32_t name_length);
uint32_t usfx_attribute_lookup(const char *name_bytes, uint32_t name_length);

// Inverse maps, for diagnostics and tests. Never NULL; unknown ids yield "?".
const char *usfx_element_name(uint32_t element);
const char *usfx_attribute_name(uint32_t attribute);

// ---------------------------------------------------------------------------
// Events. All spans point into the input buffer or into library scratch
// storage that stays valid until the next event. Spans are not
// NUL-terminated; always go by length.
// ---------------------------------------------------------------------------

typedef struct usfx_attr {
    uint32_t name;               // usfx_attribute id
    const char *value_bytes;     // raw, entity-encoded as in the source
    uint32_t value_length_bytes; // may be zero for valueless attributes
} usfx_attr;

typedef struct usfx_handlers {
    void *context; // threaded through every callback; may be NULL

    // Required. attrs points at a library-owned array of attr_count entries
    // (attr_count <= USFX_ATTRS_MAX, and may be zero).
    void (*on_element_start)(void *context, uint32_t element,
        const usfx_attr *attrs, uint32_t attr_count);

    // Required. Fires after all of element's content events.
    void (*on_element_end)(void *context, uint32_t element);

    // Required. Fires per maximal run of character data (and per CDATA
    // section), entity-decoded per the contract above.
    void (*on_text)(void *context, const char *bytes, uint32_t length_bytes);

    // Optional; may be NULL. Raw comment body between <!-- and -->.
    void (*on_comment)(void *context, const char *bytes, uint32_t length_bytes);

    // Optional; may be NULL. Fires immediately before each event above (start,
    // end, text, comment) with the 1-based line and column and the 0-based byte
    // offset of that event's first byte. Entity-bearing text reports the start
    // of the run, not the entity. A self-closed element fires it twice at the
    // same position: once for the start event and once for the end event. It is
    // what lets the M2 compiler attach real positions to structural errors.
    void (*on_event_position)(void *context, uint32_t line, uint32_t column,
        uint32_t byte_offset);
} usfx_handlers;

// Parse one whole USFX document in a single synchronous call. The handlers
// struct must stay valid for the duration of the call. diag_out may be NULL;
// when non-NULL it is filled on any error return.
usfx_status usfx_parse(const char *bytes, uint32_t length_bytes,
    const usfx_handlers *handlers, usfx_diag *diag_out);

// ---------------------------------------------------------------------------
// Entity decoding for raw spans (attribute values, comments). Decodes the five
// predefined entities plus decimal and hexadecimal numeric references into
// target. Returns USFX_OK and writes the decoded length through
// decoded_length_bytes, or an error code; target is left in an unspecified
// state on error. Decoded output is at most source_length bytes long, so
// target_capacity >= source_length is always sufficient. Numeric references
// must encode valid Unicode: values above 0x10FFFF and surrogate halves
// (0xD800..0xDFFF) are rejected with USFX_ERR_ENTITY_RANGE.
// ---------------------------------------------------------------------------

usfx_status usfx_entity_decode(char *target, uint32_t target_capacity,
    const char *source_bytes, uint32_t source_length_bytes,
    uint32_t *decoded_length_bytes);

// ===========================================================================
// M2 — compiled record stream and BCV index
// ===========================================================================
//
// M1 answers "what happened next?" for a streaming consumer. M3's renderers and
// the WASM reader need the other shape: a flat document that can be walked by
// index, with constant-time book/chapter/verse lookup. usfx_compile runs the M1
// tokenizer once, lowers every event into fixed-width records plus one byte
// pool, and fills three index arrays in the same pass. The resulting usfx_doc
// points only at caller-provided buffers: no allocation, no hidden growth, and
// no reference to the input bytes after usfx_compile returns.
//
// The compiler owns the document-level rules a tokenizer must not: the root
// element name, book/chapter/verse placement, and BCV number parsing.
// Irregular-but-displayable data (duplicate or descending BCV entries) is kept
// in encounter order for M5 to flag; compilation is not a validator.

// ---------------------------------------------------------------------------
// M2.1 — Book vocabulary.
// ---------------------------------------------------------------------------
//
// The 66-book USFM canon, the front/back-matter codes real USFX files use
// (FRT, BAK), and the deuterocanonical codes the WEB fixture carries. IDs are
// consecutive and sorted by ASCII code (digits before letters), so the enum and
// the lookup table can be checked against one list.
//
// USFX_BOOK_OTHER is the catch-all for a well-formed 3-byte code that is not in
// this table; the raw code still lives in the pool, so callers can print it and
// a later revision can give it a name without recompiling existing documents.
// The compiler enforces the 3-byte [A-Z0-9] grammar before classification.
//
// USFX_BOOK_NONE is 0 ("not applicable"), matching the element and attribute
// conventions. IDs freeze at first external release.

typedef enum usfx_book {
    USFX_BOOK_NONE = 0,
    USFX_BOOK_1CH = 1,
    USFX_BOOK_1CO = 2,
    USFX_BOOK_1ES = 3,
    USFX_BOOK_1JN = 4,
    USFX_BOOK_1KI = 5,
    USFX_BOOK_1MA = 6,
    USFX_BOOK_1PE = 7,
    USFX_BOOK_1SA = 8,
    USFX_BOOK_1TH = 9,
    USFX_BOOK_1TI = 10,
    USFX_BOOK_2CH = 11,
    USFX_BOOK_2CO = 12,
    USFX_BOOK_2ES = 13,
    USFX_BOOK_2JN = 14,
    USFX_BOOK_2KI = 15,
    USFX_BOOK_2MA = 16,
    USFX_BOOK_2PE = 17,
    USFX_BOOK_2SA = 18,
    USFX_BOOK_2TH = 19,
    USFX_BOOK_2TI = 20,
    USFX_BOOK_3JN = 21,
    USFX_BOOK_3MA = 22,
    USFX_BOOK_4MA = 23,
    USFX_BOOK_ACT = 24,
    USFX_BOOK_AMO = 25,
    USFX_BOOK_BAK = 26,
    USFX_BOOK_BAR = 27,
    USFX_BOOK_COL = 28,
    USFX_BOOK_DAG = 29,
    USFX_BOOK_DAN = 30,
    USFX_BOOK_DEU = 31,
    USFX_BOOK_ECC = 32,
    USFX_BOOK_EPH = 33,
    USFX_BOOK_ESG = 34,
    USFX_BOOK_EST = 35,
    USFX_BOOK_EXO = 36,
    USFX_BOOK_EZK = 37,
    USFX_BOOK_EZR = 38,
    USFX_BOOK_FRT = 39,
    USFX_BOOK_GAL = 40,
    USFX_BOOK_GEN = 41,
    USFX_BOOK_GLO = 42,
    USFX_BOOK_HAB = 43,
    USFX_BOOK_HAG = 44,
    USFX_BOOK_HEB = 45,
    USFX_BOOK_HOS = 46,
    USFX_BOOK_ISA = 47,
    USFX_BOOK_JAS = 48,
    USFX_BOOK_JDG = 49,
    USFX_BOOK_JDT = 50,
    USFX_BOOK_JER = 51,
    USFX_BOOK_JHN = 52,
    USFX_BOOK_JOB = 53,
    USFX_BOOK_JOL = 54,
    USFX_BOOK_JON = 55,
    USFX_BOOK_JOS = 56,
    USFX_BOOK_JUD = 57,
    USFX_BOOK_LAM = 58,
    USFX_BOOK_LEV = 59,
    USFX_BOOK_LUK = 60,
    USFX_BOOK_MAL = 61,
    USFX_BOOK_MAN = 62,
    USFX_BOOK_MAT = 63,
    USFX_BOOK_MIC = 64,
    USFX_BOOK_MRK = 65,
    USFX_BOOK_NAM = 66,
    USFX_BOOK_NEH = 67,
    USFX_BOOK_NUM = 68,
    USFX_BOOK_OBA = 69,
    USFX_BOOK_PHM = 70,
    USFX_BOOK_PHP = 71,
    USFX_BOOK_PRO = 72,
    USFX_BOOK_PS2 = 73,
    USFX_BOOK_PSA = 74,
    USFX_BOOK_REV = 75,
    USFX_BOOK_ROM = 76,
    USFX_BOOK_RUT = 77,
    USFX_BOOK_SIR = 78,
    USFX_BOOK_SNG = 79,
    USFX_BOOK_TIT = 80,
    USFX_BOOK_TOB = 81,
    USFX_BOOK_WIS = 82,
    USFX_BOOK_ZEC = 83,
    USFX_BOOK_ZEP = 84,
    USFX_BOOK_OTHER = 85,
    USFX_BOOK_COUNT = 86,
} usfx_book;

// Map a raw code to its id. An unknown non-empty code yields USFX_BOOK_OTHER; a
// zero-length code yields USFX_BOOK_NONE. Comparison is case-sensitive: USFM
// codes are uppercase, and accepting "gen" would hide a producer bug in the
// same way that case-insensitive XML names would.
uint32_t usfx_book_lookup(const char *code_bytes, uint32_t code_length);

// Testament of a usfx_book id: 0 = Old Testament, 1 = New Testament, 2 = other
// (front/back matter, deuterocanon, NONE or OTHER). The book enum is
// alphabetical rather than canonical, so membership is an explicit set — no
// numeric range can express it. Callers that only have a raw code compose this
// with usfx_book_lookup.
uint32_t usfx_book_testament(uint32_t book);

// Inverse map for diagnostics and tests. Never NULL: NONE is "null", OTHER is
// "other", and out-of-range ids are "?".
const char *usfx_book_name(uint32_t book);

// ---------------------------------------------------------------------------
// M2.2 — Records and the byte pool.
// ---------------------------------------------------------------------------
//
// A record is exactly eight bytes: a u32 op and a u32 payload. Records appear
// in document order. Comments are not recorded (no renderer consumes them);
// zero-length text is not recorded because it carries nothing.
//
// Element starts use the element id itself as the op:
//
//     op in [USFX_RECORD_ELEMENT_START_MIN, USFX_RECORD_ELEMENT_START_MAX]
//         -> start of element `op`; payload is the pool offset of its
//            attribute blob, or USFX_POOL_OFFSET_NONE when it has none.
//     op == USFX_RECORD_ELEMENT_END
//         -> end of element `payload`.
//     op == USFX_RECORD_TEXT
//         -> text; payload is the pool offset of a length-prefixed blob.
//
// Why the element id lives in the op: a pool offset needs all 32 payload bits
// (the pool is caller-sized and may exceed 16 MiB), while an element id needs
// only seven. Overloading op keeps exactly one record per event and makes
// classification one comparison; the reserved ops start at 128, leaving room
// for 127 element ids. The alternative -- a separate attributes record or an
// eight-byte header per element -- doubles records or wastes pool space.
//
// Pool offset 0 is reserved and never names a blob, so it can mean "no
// attributes" in an element-start record. The compiler zero-fills the reserved
// word and all alignment padding, so the used prefix never exposes stale bytes.
//
// Attribute blob (all fields native-endian, u32 fields at 4-byte offsets):
//
//     u32 attr_count
//     attr_count times:
//         u32 name                       usfx_attribute id
//         u32 value_length_bytes
//         u8  value[value_length_bytes]  raw, entity-encoded as in the source
//         zero padding to a 4-byte boundary
//
// Text blob:
//
//     u32 length_bytes
//     u8  bytes[length_bytes]            decoded, as on_text delivered it
//     zero padding to a 4-byte boundary
//
// The pool base itself may be unaligned, so portable readers use memcpy. The
// compiled document is an in-memory product, not a wire format: endianness is
// deliberately not normalized.

#define USFX_POOL_OFFSET_NONE 0u

typedef enum usfx_record_op {
    USFX_RECORD_NONE = 0,
    // Element starts occupy the range below USFX_RECORD_ELEMENT_END; the op is
    // the usfx_element id, not a separate record kind.
    USFX_RECORD_ELEMENT_START_MIN = USFX_ELEMENT_ADD,
    USFX_RECORD_ELEMENT_START_MAX = USFX_ELEMENT_ZCY,
    USFX_RECORD_ELEMENT_END = 128,
    USFX_RECORD_TEXT = 129,
    USFX_RECORD_COUNT = 130,
} usfx_record_op;

typedef struct usfx_record {
    uint32_t op;      // record kind, or usfx_element id for an element start
    uint32_t payload; // element id (end), pool offset (start/text), else 0
} usfx_record;

// ---------------------------------------------------------------------------
// M2.3 — Index entries.
// ---------------------------------------------------------------------------
//
// All arrays are in document/encounter order. Ranges are half-open: a record
// range [record_offset, record_end) starts at the element's start record and
// stops before the next sibling chapter or the containing book's end record.
// A synthesized number-0 chapter starts one record after its <book> start (it
// has no c/cp record) and ends at the book's end record. The end record itself
// is therefore not part of the range, which is what a renderer wants: it walks
// contents, not closers it already knows.

typedef struct usfx_book_entry {
    uint32_t book;              // usfx_book id; USFX_BOOK_OTHER when unknown
    uint32_t code_offset_bytes; // pool offset of the raw code span
    uint32_t code_length_bytes; // code length in bytes (normally 3)
    uint32_t record_offset;     // index of the <book> start record
    uint32_t record_end;        // index of the </book> end record
    uint32_t chapter_first;     // index into usfx_doc.chapters
    uint32_t chapter_count;     // always >= 1 (a chapter-0 entry is synthesized)
} usfx_book_entry;

// code_offset_bytes points into the book's attribute blob, where the raw id
// value was already copied; the index does not duplicate the bytes. The span is
// not NUL-terminated. An unknown code keeps its exact spelling here.

typedef struct usfx_chapter_entry {
    uint32_t book;          // usfx_book id of the containing book
    uint32_t book_index;    // index into usfx_doc.books
    uint32_t number;        // parsed c/cp id, or 0 for a synthesized chapter
    uint32_t record_offset; // <c>/<cp> start, or book start + 1 when synthesized
    uint32_t record_end;    // next chapter start, or the book's end record
    uint32_t verse_first;   // index into usfx_doc.verses
    uint32_t verse_count;
} usfx_chapter_entry;

typedef struct usfx_verse_entry {
    uint32_t book;          // usfx_book id
    uint32_t chapter;       // chapter number (not an index)
    uint32_t verse;         // start number of the id (ranges keep only start)
    uint32_t record_offset; // index of the <v> start record
} usfx_verse_entry;

// ---------------------------------------------------------------------------
// M2.4 — Caller-provided buffers and the compiled view.
// ---------------------------------------------------------------------------
//
// The buffer is the limit: there is no library-side maximum for books,
// chapters, verses, records, or pool bytes beyond the u32 range and the M1
// input ceiling. A capacity of zero is legal (and makes the first append of
// that kind fail with the corresponding overflow code); a non-zero capacity
// requires a non-NULL pointer. The compiler does not pre-count the document.

typedef struct usfx_compile_buffers {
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
} usfx_compile_buffers;

// A usfx_doc aliases the caller's buffers and stays valid only while those
// buffers are unchanged. Its counts are the number of valid entries, which may
// be smaller than the capacities passed to usfx_compile.
typedef struct usfx_doc {
    const usfx_record *records;
    uint32_t record_count;

    const char *pool;
    uint32_t pool_length_bytes; // used bytes, including the reserved word and padding

    const usfx_book_entry *books;
    uint32_t book_count;

    const usfx_chapter_entry *chapters;
    uint32_t chapter_count;

    const usfx_verse_entry *verses;
    uint32_t verse_count;
} usfx_doc;

// ---------------------------------------------------------------------------
// M2.5 — Compilation.
// ---------------------------------------------------------------------------
//
// usfx_compile parses with the M1 tokenizer and, from the same callbacks,
// appends records and pool blobs and fills the three index arrays. It inherits
// every M1 input rule (length limit, UTF-8 declaration, vocabulary, nesting
// limit) and adds the document rules below.
//
// Document rules enforced here (the tokenizer deliberately knows none of them):
//
//   - The document element must be <usfx>; anything else is
//     USFX_ERR_ROOT_ELEMENT. The M1 parser already guarantees exactly one root
//     and balanced nesting.
//   - <book> must be a direct child of <usfx>; a nested or misplaced book is
//     USFX_ERR_BOOK_CONTEXT.
//   - <book id="..."> is required, exactly three bytes long, and each byte is
//     an ASCII uppercase letter or digit; anything else is USFX_ERR_BOOK_CODE.
//     The code is read as raw bytes (the M1 attribute contract): USFX writers
//     do not entity-encode BCV fields. A well-formed code outside the table
//     becomes USFX_BOOK_OTHER with the raw spelling preserved.
//   - <c id="N"> and <cp id="N"> both open a chapter and require an open book
//     (USFX_ERR_CHAPTER_CONTEXT). They are otherwise identical: real USFX uses
//     <cp id="151"/> to carry Psalm 151's chapter number. The id must be a plain
//     decimal number fitting uint32_t; otherwise USFX_ERR_CHAPTER_NUMBER.
//   - A book with no <c>/<cp> records gets one synthesized chapter when it
//     closes: number 0, range [book.record_offset + 1, book.record_end), and
//     no verses. Every book therefore has at least one chapter entry, and a
//     chapter-scoped renderer can display front matter and glossaries without
//     a separate code path.
//   - <v id="N"> requires an open chapter, wherever it appears inside the book
//     (real files nest it in <p> and <q>), else USFX_ERR_VERSE_CONTEXT. The id
//     must be N or N-M, both decimal; only the start N is stored, because a
//     range is one printed verse number in USFX, not two verse entries. Any
//     other spelling is USFX_ERR_VERSE_NUMBER.
//   - Duplicate, descending, or otherwise out-of-order book/chapter/verse
//     sequences are preserved in encounter order and are not errors. M5 owns
//     anomaly reporting; refusing them here would make the renderer unable to
//     display documents whose numbering is unusual but intentional.
//
// Buffer order: an event reserves its record first and then any pool blob it
// references, so a record that fits but a blob that does not returns
// USFX_ERR_POOL_OVERFLOW. Index buffers (books, chapters, verses) are checked
// before anything is written for that event, so an index capacity failure wins
// over record/pool failures for the same event. Buffer exhaustion does not
// abort the tokenizer (M1 callbacks cannot signal stop), but callbacks stop
// appending, so the first error is stable.
//
// *doc_out is zeroed at entry and is meaningful only when USFX_OK is returned.
// On error the caller's buffers are unspecified. Parse failures keep their
// precise M1 diagnostic. A compiler-detected structural or buffer failure
// reports the element being processed and the position of that element's event
// (through on_event_position); lexical and UTF-8 failures remain the parser's.
// diag_out may be NULL.

usfx_status usfx_compile(const char *bytes, uint32_t length_bytes,
    const usfx_compile_buffers *buffers, usfx_doc *doc_out, usfx_diag *diag_out);

// ---------------------------------------------------------------------------
// M2.6 — Queries.
// ---------------------------------------------------------------------------
//
// Indices are programmer obligations, exactly like array indices in M1's
// buffer API: out-of-range values assert rather than return an error status.
// All counts and indices are uint32_t; spans are returned as pool offsets so no
// pointer arithmetic is part of the contract.

uint32_t usfx_doc_book_count(const usfx_doc *doc);

// id is a usfx_book value; USFX_BOOK_OTHER for a code outside the table.
uint32_t usfx_doc_book_id(const usfx_doc *doc, uint32_t book_index);

// Returns the raw code length and writes its pool offset through
// code_offset_bytes_out. The bytes are not NUL-terminated.
uint32_t usfx_doc_book_code(const usfx_doc *doc, uint32_t book_index,
    uint32_t *code_offset_bytes_out);

uint32_t usfx_doc_chapter_count(const usfx_doc *doc, uint32_t book_index);

uint32_t usfx_doc_chapter_number(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index);

// Returns the number of records in the chapter's half-open range and writes the
// first record index. A renderer walks records[first .. first + count).
uint32_t usfx_doc_chapter_records(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index, uint32_t *first_record_out);

uint32_t usfx_doc_verse_count(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index);

// Returns the verse's START number (a range such as "15-16" yields 15).
uint32_t usfx_doc_verse_number(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index, uint32_t verse_index);

// Returns the document's declared language code, from the first <languageCode>
// element-start followed by its first TEXT record. The span points into the
// compiled pool and is not NUL-terminated. Returns 1 on success with both outs
// filled; returns 0 with both outs zeroed when the element or its text is
// absent. Both out-parameters are required. The scan is bounded by record_count
// and never looks past it, so a malformed document reports absence, not an
// out-of-range read.
uint32_t usfx_doc_language_code(const usfx_doc *doc,
    uint32_t *offset_bytes_out, uint32_t *length_bytes_out);

// ---------------------------------------------------------------------------
// M2.7 — Compile-time relationships.
// ---------------------------------------------------------------------------
//
// These are C11 assertions. The header stays C++-compatible for its extern "C"
// consumers, and C++ has static_assert under a different spelling, so the
// checks are limited to the C build; stream.c asserts the same relationships
// again for every translation unit that implements the compiler.

#ifndef __cplusplus
_Static_assert(sizeof(uint32_t) == 4, "u32 must be exactly four bytes");
_Static_assert(sizeof(usfx_record) == 8, "a record must stay exactly eight bytes");
_Static_assert((uint32_t)USFX_RECORD_ELEMENT_START_MIN == (uint32_t)USFX_ELEMENT_ADD,
    "element-start ops must begin at the first real element id");
_Static_assert((uint32_t)USFX_RECORD_ELEMENT_START_MAX == (uint32_t)USFX_ELEMENT_ZCY,
    "element-start ops must end at the last real element id");
_Static_assert((uint32_t)USFX_ELEMENT_COUNT <= (uint32_t)USFX_RECORD_ELEMENT_END,
    "element ids must not collide with the reserved record ops");
_Static_assert(USFX_RECORD_ELEMENT_END < USFX_RECORD_TEXT,
    "record ops above the element range must stay ordered");
_Static_assert(USFX_RECORD_COUNT == USFX_RECORD_TEXT + 1,
    "USFX_RECORD_COUNT must be one past the last op");
_Static_assert(USFX_POOL_OFFSET_NONE == 0, "the no-attributes sentinel must be zero");
_Static_assert(USFX_BOOK_OTHER == USFX_BOOK_ZEP + 1,
    "USFX_BOOK_OTHER must follow the alphabetical book range");
_Static_assert(USFX_BOOK_COUNT == USFX_BOOK_OTHER + 1,
    "USFX_BOOK_COUNT must be one past USFX_BOOK_OTHER");
_Static_assert(USFX_BOOK_COUNT == 86, "84 named books plus OTHER and COUNT");
_Static_assert(sizeof(usfx_book_entry) % sizeof(uint32_t) == 0,
    "index entries must contain only explicit u32 fields");
_Static_assert(sizeof(usfx_chapter_entry) % sizeof(uint32_t) == 0,
    "index entries must contain only explicit u32 fields");
_Static_assert(sizeof(usfx_verse_entry) % sizeof(uint32_t) == 0,
    "index entries must contain only explicit u32 fields");
#endif // __cplusplus

// ===========================================================================
// M3 — renderers over the compiled stream
// ===========================================================================
//
// M2 turned a document into records, a pool, and a BCV index. The renderers are
// pure functions over that product: they never read the input buffer, never
// allocate, never recurse, and never look at records outside the requested
// range. Each walks the range once and appends to a caller buffer. They are the
// proof of the M2 model: if a renderer needs something the stream does not
// carry, the stream is wrong.
//
// Both renderers are non-reentrant for the same reason as usfx_parse: each owns
// one static scratch buffer used to entity-decode one attribute value at a
// time. Text needs no scratch because M2 stored it decoded.
//
// ATTRIBUTE SCRATCH: a raw attribute value longer than USFX_TEXT_BYTES_MAX
// cannot be decoded into the scratch buffer and fails with
// USFX_ERR_RENDER_ATTRIBUTE. In practice only word-level attributes
// (lemma/strong) approach even a few dozen bytes. Malformed or out-of-range
// entities in an attribute propagate USFX_ERR_BAD_ENTITY or
// USFX_ERR_ENTITY_RANGE from usfx_entity_decode.
//
// OUTPUT BUFFERS: on success the returned length excludes a NUL terminator. A
// NUL is written when capacity > length, so a caller passing length + 1 receives
// a C string. On overflow the output is unspecified, the length out-parameter is
// untouched, and the caller retries with a larger buffer; nothing is silently
// truncated.

// ---------------------------------------------------------------------------
// M3.1 — HTML chapter fragments.
// ---------------------------------------------------------------------------
//
// usfx_render_html renders exactly one chapter as a self-contained fragment:
//
//   <section class="chapter" id="C-GEN-1" data-book="GEN" data-chapter="1">
//   <div class="chapter-label" id="V-GEN-1-0">1</div>
//   ... one element per record ...
//   </section>
//
// The wrapper is always emitted, even for an empty chapter, so the fragment is
// never ambiguous. The label is emitted for chapter numbers greater than zero
// only: number 0 is the synthesized view of a book with no c/cp records, so a
// visible "0" would be misleading. The code is the raw book code and the number
// is the M2 chapter number. <cl> remains visible as a span when present, so a
// localised label is not lost.
//
// IDS ARE CHAPTER-QUALIFIED. Define key = "{code}-{number}"; the section is
// "C-{key}", the label is "V-{key}-0", and a verse is "V-{key}-{id}". Two
// chapters concatenated into one page therefore cannot collide. Duplicate book
// codes are an M5 anomaly; they are the only way these ids can collide.
//
// The walk is exactly the half-open range returned by usfx_doc_chapter_records,
// [record_offset, record_end). The c/cp record that opens the range contributes
// only the wrapper identity; ve contributes nothing.
//
// CLASSES AND MARKERS. Every paragraph or character element gets a CSS marker:
//
//   marker = decoded "sfm", else decoded "style", else the element name;
//   if "level" is present and not 1, and the marker does not already end with
//   the decimal level, append the level (q + level 2 -> q2; style q2 + level 2
//   stays q2).
//
// The marker is sanitised to [A-Za-z0-9_-]; any other byte becomes '-'. This
// keeps a document from injecting arbitrary class syntax while preserving the
// familiar sfm/style vocabulary. Markers are not looked up in a presentation
// table: the raw marker is the contract, exactly as USFM treats it.
//
// BLOCK VS INLINE. Elements whose SFMInfo kind is "paragraph" render as
// <div class="marker">...</div>; character and note-field elements render as
// <span class="marker">...</span>. A <div> rather than a <p> permits tables and
// sidebars inside a paragraph without invalid nesting. Representative paragraph
// elements: p, para, q, b, mt, mte, d, qd, s, ms, mr, sr, sp, m, mi, nb, pi, pc,
// pm, pr, ps, li, lit, qr, qc, qm, qa, and the intro/embedded variants.
// Representative character elements: add, bd, bdit, bk, char, em, it, k, nd, no,
// ord, pn, qac, qt, rq, sc, sig, sls, sup, tl, w, wa, wg, wh, wj, wr, zc*.
//
// SPECIAL ELEMENTS:
//
//   v        <span class="verse" id="V-{key}-{id}" data-bcv="{bcv}"
//            data-vp="{vp}" data-verse-number="{start}">{id}</span>, omitting
//            data attributes with no source. data-verse-number is the parsed
//            start number of the verse id, so a search hit can scroll to the
//            verse without reconstructing the raw id. The v element's own
//            children are suppressed: USFX generates that text from the id,
//            and rendering both would duplicate the number.
//
// JUMP CONTRACT: a search hit's verse_number matches a chapter verse span's
// data-verse-number. Duplicate numbers are possible in unusual documents; the
// page scrolls to the first matching span.
//   c cp     nothing: the section wrapper carries the chapter identity.
//   ve       nothing.
//   b        <div class="b">&#160;</div>.
//   ca va vp <span class="ca">content</span> and likewise for va/vp.
//   milestone <span class="milestone" data-sfm="..." data-level="..."
//            data-attribute="..."></span> plus any content.
//   table    <table class="table"><tbody> ... </tbody></table>.
//   tr       <tr> ... </tr>.
//   th thr   <th class="th"> / <th class="thr">.
//   tc tcr   <td class="tc"> / <td class="tcr">.
//   f ef     <span class="note f" role="doc-footnote" data-caller="...">
//            <sup class="notemark">caller-or-*</sup> ... </span>.
//   x ex     the same shape with class "note x"; children xo/xt/xk/xq render
//            as their own spans. Notes stay inline so the fragment is
//            standalone; a reader that wants endnotes can move the spans
//            without re-parsing. A caller of "+" shows "*"; "-" shows no mark;
//            any other value is shown verbatim.
//   w        <span class="w" data-strong="..." ...>content</span>. Every
//            attribute on the element is surfaced as data-<attribute> in source
//            order, so no word-level information is lost. Values are
//            entity-decoded and escaped. A word outside notes also carries
//            data-v="{start}" from its enclosing v; inside a d title outside
//            any verse it carries data-v="0". Words in f/ef/x/ex, or outside
//            both a verse and a d title, omit data-v so note text and headings
//            cannot be mistaken for verse text by the reader's matcher.
//   ref      <a class="ref" href="#{tgt}">content</a> when tgt is present, else
//            <span class="ref">content</span>.
//   jmp      <span class="jmp" data-link-id="{link-id}">content</span>.
//   sidebar  <aside class="sidebar">content</aside>.
//   periph   <section class="periph">content</section>.
//   fig      <figure class="fig">content</figure>; caption renders as
//            <figcaption class="caption">, other children as their own spans.
//            catalog is emitted as a span, never as an <img>: a renderer must
//            not turn an untrusted document into an active resource load.
//   optionalLineBreak <wbr>.
//
// SUPPRESSED: usfx, book, id, h, languageCode, toc, toca, rem, ide, usfm, ndx,
// sectionBoundary, generated, and the fig children catalog/description/size/
// location/copyright/reference when they appear outside fig. These are metadata
// or text USFX derives from other data; rendering them again would duplicate or
// mislead. Unknown elements are not suppressed: they render as
// <span class="element-name"> so their text survives.
//
// ESCAPING: text escapes &, < and >; attribute values also escape " and '.
// NUL and C0 controls other than tab, LF and CR become U+FFFD (UTF-8 EF BF BD),
// so the fragment is always well-formed UTF-8 text.

// ---------------------------------------------------------------------------
// M3.2 — USFM book rendering.
// ---------------------------------------------------------------------------
//
// usfx_render_usfm renders one book's record range as USFM 3.0 text, in source
// order. The output ends with a newline when non-empty. The walk is the
// half-open range [book.record_offset, book.record_end) from the M2 entry.
//
// MARKER RULE: the USFM marker for an element is its decoded "style"
// attribute, else its decoded "sfm" attribute, else the element name. Style
// comes first because it preserves the original marker including its level
// suffix (mt1, is1, q2); sfm holds the base marker that HTML uses for CSS. A
// milestone takes its marker from "sfm" specifically.
//
// PARAGRAPH elements (SFMInfo kind paragraph) emit
//
//   \{marker} content\n
//
// starting on a fresh line. CHARACTER and note-field elements emit
//
//   \{marker} content\{marker}*
//
// except the note fields listed below, which stay open until the next field
// marker. This mirrors USFM's own distinction between paragraph markers and
// character markers. Each note field is separated from the previous output by
// exactly one space; the enclosing \f or \x supplies the closing marker.
//
// SPECIAL FORMS:
//
//   book      nothing (the book was selected by index).
//   id        \id {id attribute} {content when non-empty}\n
//   ide       \ide {content, else charset attribute}\n
//   h         \h {content}\n
//   toc       \toc{level} {content}\n   (level defaults to 1)
//   toca      \toca{level} {content}\n
//   c         \c {id attribute}\n   (c content is generated and suppressed)
//   cp        \cp {id attribute}\n
//   v         \v {id attribute}    (v content is generated and suppressed)
//   ve        nothing.
//   va vp ca  \va {content}\va*  \vp {content}\vp*  \ca {content}\ca*
//   b         \b\n
//   f ef      \f {caller} children \f*   (caller omitted when "-")
//   x ex      \x {caller} children \x*
//   fr fk fq fqa fl fv fw fp xo xt xk xq xot xnt xta xdc fdc
//             \{marker} {content} with no closing marker: USFM notes are
//             field-delimited, not nested.
//   w         \w {content}|strong="..." lemma="..." morph="..." ...\w*
//             Attributes are emitted in a fixed order: strong, lemma, morph,
//             gloss, plural, srcloc, src, who, link-href, link-title, link-id.
//             "strong" wins over "s"; "lemma" wins over "l"; "m" wins over
//             "x-morph". A value containing '"', '|', CR or LF fails with
//             USFX_ERR_RENDER_ATTRIBUTE because it cannot be represented.
//   table     nothing; rows carry the structure.
//   tr        \tr at line start; a newline ends the row.
//   th thr    \th{level} / \thr{level} (level is the column; omitted if absent)
//   tc tcr    \tc{level} / \tcr{level}
//   fig       \fig {description}|src="..."|size="..."|loc="..."|copy="..."
//             |cap="..."|ref="..."\fig* . Children populate those fields and
//             are not emitted separately; a field with no source is omitted.
//   milestone \{sfm} {content} (level and attribute are dropped: USFM 3.0 has
//             no portable generic milestone carrier).
//   rem       \rem {content}\n
//   usfm      \usfm {content}\n
//   ndx       \ndx {content}\ndx*
//   periph    \periph {content}\n
//   ref jmp   The link wrapper is dropped and its text content is emitted
//             inline. USFM has no portable link-target syntax, so tgt/web/
//             link-* are lost here; that is the documented loss of the USFM
//             projection.
//   sidebar   no marker; content is emitted inline.
//   usfx languageCode catalog description size location copyright caption
//   reference
//             nothing: container metadata or fig fields, which fig consumes when
//             they occur inside it.
//   generated sectionBoundary optionalLineBreak
//             nothing: derived text and layout hints.
//
// TEXT: emitted verbatim except NUL and C0 controls other than tab, LF and CR,
// which become U+FFFD. A literal backslash in text is not escaped: USFM has no
// escape sequence, and inventing one would break the round-trip. M5 may flag
// such documents.

// ---------------------------------------------------------------------------
// M3.3 — Shared walk, errors, and assertions.
// ---------------------------------------------------------------------------
//
// Both functions walk doc->records over the requested range and read attribute
// and text blobs from doc->pool using the M2 layout. They never touch the
// original input. Record ops outside the M2 vocabulary, pool offsets outside
// pool_length_bytes, and entry ranges outside record_count are programmer
// errors (the doc did not come from usfx_compile): they assert.
//
// Query indices follow the M2 convention: book_index and chapter_index are
// programmer obligations and assert when out of range. out_buffer may be NULL
// only when out_capacity_bytes is zero; the length out-parameter is required.
//
// Renderer diagnostics differ from M1/M2 because there are no input byte
// offsets. On error, diag.element is the element being rendered, line and
// column are zero, and byte_offset carries the 0-based record index in
// doc->records. This is the renderer's coordinate space; a caller that wants a
// byte position must use the compiler's diagnostic on the original input.
// diag_out may be NULL and is zeroed at entry.

usfx_status usfx_render_html(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index, char *out_buffer, uint32_t out_capacity_bytes,
    uint32_t *html_length_bytes_out, usfx_diag *diag_out);

usfx_status usfx_render_usfm(const usfx_doc *doc, uint32_t book_index,
    char *out_buffer, uint32_t out_capacity_bytes,
    uint32_t *usfm_length_bytes_out, usfx_diag *diag_out);

// ===========================================================================
// M5 — study-app search, book list, and neighbour navigation
// ===========================================================================
//
// The page owns only wiring: fetch/copy/compile, insert fragments, delegate
// clicks, read/write the hash, toggle a CSS class, copy a link. Every decision
// about what is scripture, what matches, what an excerpt says, which book is
// selected, and which chapter is next lives here. That is what keeps the JS
// small enough to audit in one screen.

// ---------------------------------------------------------------------------
// M5.0 — English display names.
// ---------------------------------------------------------------------------
//
// The page must not own a code→name table: the book list is rendered in C, and
// M5 is English-only presentation. This table is keyed by usfx_book id and sits
// next to the code table in stream.c. Names are stable presentation data, but
// unlike enum ids they are not an ABI freeze point; a later localisation can
// change them without renumbering books.
//
// USFX_BOOK_OTHER has no raw code in this signature, so the accessor returns
// "Other"; the book-list renderer, which has the entry, uses the raw three-byte
// code as the primary label for OTHER. Unknown/out-of-range ids return "?".
const char *usfx_book_display_name(uint32_t book);

// ---------------------------------------------------------------------------
// M5.1 — Search.
// ---------------------------------------------------------------------------
//
// SEARCH RULE: ASCII case-insensitive (A-Z fold); every other byte exact. Both
// the query and the verse text are normalized by collapsing each run of ASCII
// space/tab/LF/CR to one space and trimming the ends. This is why "kingdom of"
// matches across a source line break or across <w>…</w> word markup: matching
// runs over a verse's flattened decoded text, not over raw text runs. Matches
// are non-overlapping, left to right; after a hit the scan resumes at the end
// of the match.
//
// STRONG'S MODE: before text normalization, a query of at least two bytes whose
// first byte is H/h or G/g and whose remaining bytes are all decimal digits is
// a Strong's tag search. The digits are parsed with overflow checking and
// compared numerically, so H0222, h222 and H222 match s="H2222". Suffix or
// mixed queries (H222A, H 222, X222, 222H) and overflowing numbers are not
// Strong's mode and fall through to text search unchanged. A tagged word is a
// <w> with a matching s attribute; one verse contributes at most one hit, with
// the first non-empty tagged word's range marked in the excerpt. A verse whose
// only tagged words have no text contributes no hit. The hit struct's single
// match span is intentionally unchanged.
//
// SCRIPTURE-ONLY: text is appended only while a <v> is open, and never inside
// an f/ef/x/ex subtree, the <v> element's own generated number, the M3
// suppressed metadata set, or the annotation containers sidebar/periph/fig.
// The walk tracks an explicit ignore depth over element ids in the record
// stream; no recursion.
//
// A verse's normalized text is accumulated in a fixed
// USFX_SEARCH_VERSE_BYTES_MAX buffer inside the stack-allocated walk state.
// Unlike the renderers, search has no static scratch and is reentrant, but its
// caller frame is large: WASM callers must size their stack for it. The measured
// WEB maximum is 4,250 bytes; a larger verse is a precise
// USFX_ERR_SEARCH_VERSE_OVERFLOW rather than a silent miss. Hits never span a
// verse boundary. A query longer than
// USFX_SEARCH_QUERY_BYTES_MAX is USFX_ERR_SEARCH_QUERY_TOO_LONG; an empty or
// whitespace-only query is a successful search with zero hits.
//
// EXCERPT: up to USFX_SEARCH_EXCERPT_BEFORE_BYTES before the match, the match,
// then as much after as the 160-byte budget allows, cut at UTF-8 boundaries.
// The excerpt comes from the flattened decoded pool text the matcher already
// built: re-rendering a chapter per hit would add markup/notes and repeat work,
// while the pool is the authoritative decoded scripture text. The ellipsis
// flags say whether text was omitted at either end.

#define USFX_SEARCH_QUERY_BYTES_MAX 64u
#define USFX_SEARCH_EXCERPT_BYTES_MAX 160u
#define USFX_SEARCH_EXCERPT_BEFORE_BYTES 32u
#define USFX_SEARCH_VERSE_BYTES_MAX 16384u
// Results are paged ten hits at a time. The composer clamps the window to the
// stored hit count; the WASM adapter proves this fits its 1024-hit cap.
#define USFX_SEARCH_HITS_PER_PAGE 10u

// General "no such index" value. It is distinct from every valid book/chapter
// index and from USFX_BOOK_NONE (a vocabulary id).
#define USFX_INDEX_NONE 0xFFFFFFFFu

#define USFX_SEARCH_HIT_LEADING_ELLIPSIS 1u
#define USFX_SEARCH_HIT_TRAILING_ELLIPSIS 2u

typedef struct usfx_search_hit {
    uint32_t book_index;          // jump target, index into doc->books
    uint32_t chapter_index;       // jump target, index within that book
    uint32_t verse_number;        // start number of the verse id (ranges keep start)
    uint32_t excerpt_length_bytes;
    uint32_t match_offset_bytes;  // match start within excerpt
    uint32_t match_length_bytes;  // query length, or tagged-word length in Strong's mode
    uint32_t flags;               // USFX_SEARCH_HIT_*_ELLIPSIS
    char excerpt[USFX_SEARCH_EXCERPT_BYTES_MAX];
} usfx_search_hit;

// Search the scripture text of the compiled document. Hits are in document
// order. The first hits_capacity matches are stored; if more exist,
// *truncated_out is set to 1 and *hit_count_out is hits_capacity. hits_out may
// be NULL only when hits_capacity is zero. A query that is empty after
// normalization succeeds with zero hits.
//
// The result is USFX_OK for every valid search, including a miss: missing is
// not an error. On USFX_ERR_SEARCH_* errors the hit count and truncated flag
// are set to zero. diag_out may be NULL; serialized search errors use
// line = column = 0 and byte_offset = the record index of the affected verse
// (or 0 for a query-length error).
usfx_status usfx_search(const usfx_doc *doc, const char *query_bytes,
    uint32_t query_length_bytes, usfx_search_hit *hits_out,
    uint32_t hits_capacity, uint32_t *hit_count_out, uint32_t *truncated_out,
    usfx_diag *diag_out);

// ---------------------------------------------------------------------------
// M5.2 — Search-hit list.
// ---------------------------------------------------------------------------
//
// Renders a self-contained fragment:
//
//   <div class="search-results">
//   <ul class="search-hits">
//   <li><a class="search-hit" href="#GEN.1.1">
//       <span class="search-reference">GEN 1:1</span>
//       <span class="search-excerpt">…<mark>kingdom</mark> of…</span>
//   </a></li>
//   </ul>
//   [<p class="search-truncated">Showing the first N matches.</p>]
//   </div>
//
// Every hit is a native link whose href is the readable reference
// "#{raw_code}.{chapter_number}.{verse_number}". The verse part is omitted when
// verse_number is 0. Hits are just links: the hash route resolves, renders, and
// scrolls; no page click dispatch is needed. No data-* jump attributes are
// emitted. Excerpt bytes are escaped; only the match span is wrapped in
// <mark>; ellipsis flags become literal ellipses. A zero-hit search renders
// <p class="search-empty">No matches.</p>; when truncated is 1 the closing
// paragraph explains that more matches exist. A zero count with truncated = 1
// means the caller supplied no hit storage and renders a "too many matches"
// paragraph instead of claiming there were none.
//
// PAGINATION. The composer renders only hits [offset, offset+10). An offset at
// or beyond hit_count clamps down to the last page's start, so a stale or
// hand-edited page shows the last page rather than an empty one. Offsets below
// one page have no previous link (unsigned underflow is not a page). When the
// query is empty no controls or range line are emitted: there is nothing to
// page through. Controls are native hash anchors, so a click re-routes and
// re-searches; the href embeds the raw query bytes with HTML-attribute escaping
// (spaces stay literal and the router decodes them) followed by "@" and the
// target offset:
//
//   <a class="hits-prev" href="#kingdom of@0">←</a>
//   <a class="hits-next" href="#kingdom of@20">→</a>
//   <span class="hits-prev disabled" aria-disabled="true">←</span>
//   <span class="hits-next disabled" aria-disabled="true">→</span>
//
// The honesty line names the exact window and whether the stored set is short:
//
//   <p class="hits-range">Showing 11–20 of 554+.</p>
//
// LEXICON CARD. When query_bytes is Strong's-shaped, lexicon is non-NULL, and
// usfx_lexicon_entry resolves the code, a card is rendered BEFORE the hit list:
//
//   <div class="lexicon-card"><div class="lexicon-code">H2222</div>
//   <div class="lexicon-primary">…</div>
//   [<div class="lexicon-scholarly">…</div>]</div>
//
// Definition text is HTML-text escaped, with one exception: a digit run of one
// to five digits immediately following a whole cue word (from/see/of/for,
// case-insensitive) and at least one whitespace byte becomes a same-language
// cross-reference: `<a class="lexicon-ref" href="#H1086">1086</a>`. The href
// keeps the ORIGINAL digits (zero padding included — numeric comparison in the
// lexicon tolerates it) and the language prefix is the card's own H/G, because
// dictionary references never cross languages. A run of six or more digits and
// un-anchored numbers stay plain text. These links use the ordinary hash
// grammar: they route to another Strong's card and its tagged verses, so no new
// hash format exists. A text query, an absent view, or a missing code leaves the
// hit list alone. Lookup normalizes a lowercase Strong's prefix for the card,
// so it appears whenever Strong's hits do.
//
// The output buffer follows the M3 rules (NUL when capacity > length, no
// silent truncation). Output overflow is USFX_ERR_HTML_OVERFLOW.

// Forward declaration: the composer takes an optional validated view without
// making every usfx.h consumer include lexicon.h. The full type lives there.
typedef struct usfx_lexicon_view usfx_lexicon_view;

usfx_status usfx_render_search_hits(const usfx_doc *doc,
    const usfx_search_hit *hits, uint32_t hit_count, uint32_t truncated,
    const usfx_lexicon_view *lexicon, const char *query_bytes,
    uint32_t query_length_bytes, uint32_t offset,
    char *out_buffer, uint32_t out_capacity_bytes, uint32_t *length_bytes_out,
    usfx_diag *diag_out);

// ---------------------------------------------------------------------------
// M5.2.1 — Word popup fragment.
// ---------------------------------------------------------------------------
//
// usfx_render_lexicon_popup builds the whole word popup in C so the page only
// inserts a string and positions it; no DOM decisions live in JS. It needs no
// compiled document: the word, code and lemma are caller-owned spans (the w
// element's textContent, s and lemma attributes) and the lexicon view is a
// separately validated blob. That is why this document-independent fragment
// reuses the shared render state with doc == NULL.
//
//   [<div class="strongs-word">{word}</div>]
//   <a class="strongs-code" href="#{code}">{code}</a>
//   [<div class="strongs-lemma">{lemma}</div>]
//   [<div class="strongs-primary">{definition}</div>]
//   [<div class="strongs-scholarly">{scholarly}</div>]
//   [<a class="strongs-external" href="https://studybible.info/strongs/{code}"
//       target="_blank" rel="noopener">lexicon ↗</a>]
//
// Empty word or lemma spans omit their line; the code anchor is always emitted,
// while the external link appears only when code_length_bytes > 0. Lengths are
// authoritative: spans need not be NUL-terminated, and NULL with length zero is
// valid. All caller bytes are HTML-text or HTML-attribute escaped, including
// the external href, so a hostile w attribute cannot break out of the markup.
//
// Definition layers use the card's lookup contract: when lexicon is non-NULL
// and the code is Strong's-shaped, the H/G prefix is folded to uppercase and
// usfx_lexicon_entry resolves the code case-sensitively. A NULL view, a missing
// or over-long code, a non-Strong's shape, or a table gap omits both layers;
// a layer whose span is empty is omitted individually. Present layers go through
// usfx_render_put_lexicon_text, so a cue word followed by one to five digits
// becomes a clickable `<a class="lexicon-ref" href="#H1086">1086</a>` in the
// code's own language. That is the card's ordinary hash route, not a new one.
//
// The output buffer follows the M3 rules: the length excludes the NUL, a NUL is
// written when capacity > length, and overflow is USFX_ERR_HTML_OVERFLOW with
// the length out-parameter untouched. diag_out may be NULL and is zeroed on
// entry; a popup has no record stream, so byte_offset is 0 and the line, column
// and element fields stay at zero.
usfx_status usfx_render_lexicon_popup(const usfx_lexicon_view *lexicon,
    const char *code_bytes, uint32_t code_length_bytes,
    const char *word_bytes, uint32_t word_length_bytes,
    const char *lemma_bytes, uint32_t lemma_length_bytes,
    char *out_buffer, uint32_t out_capacity_bytes, uint32_t *length_bytes_out,
    usfx_diag *diag_out);

// ---------------------------------------------------------------------------
// M5.3 — Book list.
// ---------------------------------------------------------------------------
//
// Renders the sidebar in document encounter order — the translation's own
// canon order, never a hardcoded Catholic/Protestant table:
//
//   <nav class="book-list" aria-label="Books"><ul>
//   <li><a class="book" href="#FRT.0" data-chapter-count="1">
//       <span class="book-name">Front Matter</span>
//       <span class="chapter-count">1</span></a></li>
//   <li><details class="book" open><summary class="selected" aria-current="page">
//       <span class="book-name">Genesis</span> <span class="book-code">GEN</span>
//       <span class="chapter-count">50</span></summary>
//       <ul class="chapters">
//       <li><a href="#GEN.1">1</a></li> ... <li><a href="#GEN.50">50</a></li>
//       </ul></details></li>
//   ...
//   </ul></nav>
//
// A book with more than one chapter is a native details/summary accordion: the
// selected book is open, its summary carries the selection hooks, and every
// chapter ENTRY becomes an anchor "#" + raw code + "." + that entry's NUMBER
// (so unusual numbering stays addressable). The selected chapter's anchor adds
// class="current". A single-chapter book (FRT, GLO, JUD, ...) stays a plain
// anchor, because a one-item expander adds a click without adding a choice.
// selected_chapter_index is a within-book index; USFX_INDEX_NONE or any value
// outside the book's chapter range highlights nothing. As before, the display
// name from M5.0 is primary, the raw code secondary (or primary for OTHER),
// and no data-book-index is emitted: native hash navigation is the only path.
// Every book has at least one chapter entry: a book with no c/cp records gets
// a synthesized number-0 chapter. selected_book_index == USFX_INDEX_NONE, or
// any index beyond book_count, selects nothing.
usfx_status usfx_render_book_list(const usfx_doc *doc,
    uint32_t selected_book_index, uint32_t selected_chapter_index,
    char *out_buffer, uint32_t out_capacity_bytes, uint32_t *length_bytes_out,
    usfx_diag *diag_out);

// ---------------------------------------------------------------------------
// M5.3.1 — Book lookup by raw code.
// ---------------------------------------------------------------------------
//
// Returns the document-order index of the book whose raw code matches exactly
// (case-sensitive). Raw entry bytes are compared rather than enum ids, so a
// USFX_BOOK_OTHER book remains findable by its own spelling. A zero-length code
// returns USFX_INDEX_NONE without inspecting the pointer. The caller must pass
// code_bytes == NULL only when code_length_bytes is zero.
uint32_t usfx_doc_book_index_of_code(const usfx_doc *doc,
    const char *code_bytes, uint32_t code_length_bytes);

// ---------------------------------------------------------------------------
// M5.3.2 — Reference resolution.
// ---------------------------------------------------------------------------
//
// The M3 renderer emits ref/jmp destinations as "#CODE.CHAPTER[.VERSE]", and
// this parser is the one place that interprets that format. CODE must match a
// book's raw code exactly and case-sensitively; CHAPTER and VERSE are decimal
// uint32 values with no leading/trailing whitespace and no extra punctuation.
// The chapter is resolved by number, not index. Chapter 0 is addressable when
// the book actually has a synthesized number-0 entry: CODE.0 resolves for FRT
// and GLO, while JHN.0 misses because JHN's entries start at 1. A missing verse
// or an unknown verse number still resolves the chapter with
// verse_number_out = 0 so callers land at the top; an unknown code or chapter is
// a miss.
//
// Returns 1 when resolved and 0 for every miss. A miss is an expected outcome,
// never an error. book_index_out and chapter_index_out are document-order
// indexes. All three out-parameters are required; on 0 they are set to
// USFX_INDEX_NONE, USFX_INDEX_NONE, and 0 respectively.
uint32_t usfx_doc_find_reference(const usfx_doc *doc,
    const char *reference_bytes, uint32_t reference_length_bytes,
    uint32_t *book_index_out, uint32_t *chapter_index_out,
    uint32_t *verse_number_out);

// ---------------------------------------------------------------------------
// M5.4 — Neighbour navigation.
// ---------------------------------------------------------------------------
//
// delta is -1 or +1; other values are programmer errors (assert). Navigation is
// over the global chapter order, so the last chapter of GEN returns the first
// chapter of EXO in the standard canon (or whatever book follows in document
// encounter order); the last chapter before MAT returns MAT 1. At the document
// start/end *found_out is 0 and both output indices are USFX_INDEX_NONE. That
// is USFX_OK: "no neighbour" is an expected outcome, not an error. Invalid
// input indices assert, like every other index in the API; all out-parameters
// are required.
usfx_status usfx_nav_neighbor(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index, int32_t delta, uint32_t *neighbor_book_index,
    uint32_t *neighbor_chapter_index, uint32_t *found_out);

// ---------------------------------------------------------------------------
// M5.4.1 — Hash routing.
// ---------------------------------------------------------------------------
//
// This is the complete reader hash grammar; JS is an executor only. hash_bytes
// does NOT include the leading '#'. It is the RAW browser fragment written into
// a mutable buffer of at least hash_length_bytes; usfx_route percent-decodes it
// in place before grammar dispatch (spaces arrive as %20).
// The decoded length is never larger than the input. A malformed %XX keeps the
// literal '%' and decoding continues (fail-open); '+' is literal, not space.
// View/reference/Strong's hashes contain no practical escapes, and decoding a
// literal '%' cannot create ambiguity with their grammars. The returned query
// span aliases the decoded hash buffer and remains valid until the caller
// rewrites it. The hash buffer MUST be writable because decoding is in place;
// passing a string literal is a contract violation.
//
//   empty hash                         -> DEFAULT (caller bootstrap)
//   H/G + all decimal digits           -> SEARCH (raw hash text as the query)
//   b=N&c=M[&v=K] (also bare b=N)      -> VIEW
//   otherwise, if no b field and a dot -> reference lookup (VIEW on success)
//   anything else                      -> SEARCH (raw hash text)
//
// SEARCH ONLY: a trailing "@" + decimal digits on the hash is a PAGE OFFSET.
// It is stripped from the query span and returned through search_offset_out
// (zero when absent). "H2222@20" is the query "H2222" at offset 20;
// "kingdom%20of@40" decodes to "kingdom of" at offset 40. A lone "@", an "@"
// not followed by digits, and digits that overflow uint32_t all fail open: the
// "@" remains literal query text and the offset is zero. Zero has no suffix.
// VIEW and reference routes never strip an offset; their grammars have no "@".
//
// View fields split on '&' then '='; keys b/c/v are recognized, unknown keys
// are ignored (URLSearchParams parity), and the first occurrence of a key wins.
// Non-numeric/overflowing values parse as 0. b is a book INDEX, c a chapter
// INDEX, and v a verse NUMBER. Book and chapter are clamped to 0 when out of
// range; v is emitted only when that number exists in the selected chapter,
// otherwise 0. A hash with a b field is a view even if an ignored field
// contains a dot. A reference is attempted only when no b field is present.
//
// Strong's recognition is shape-only here; usfx_search owns the overflow and
// numeric semantics. The query span is (0, decoded_hash_length) for SEARCH,
// shortened by the offset suffix when one is present, and zero for
// DEFAULT/VIEW. NULL hash with length > 0 and NULL outs assert.
typedef enum usfx_route_kind {
    USFX_ROUTE_DEFAULT = 1,
    USFX_ROUTE_VIEW = 2,
    USFX_ROUTE_SEARCH = 3,
} usfx_route_kind;

usfx_route_kind usfx_route(const usfx_doc *doc, char *hash_bytes,
    uint32_t hash_length_bytes, uint32_t *book_index_out,
    uint32_t *chapter_index_out, uint32_t *verse_number_out,
    uint32_t *query_offset_bytes, uint32_t *query_length_bytes,
    uint32_t *search_offset_out);

// ---------------------------------------------------------------------------
// M5.4.1 — Chapter navigation fragment.
// ---------------------------------------------------------------------------
//
// Emits exactly two elements, with no wrapper because the page owns its
// container. Navigation uses usfx_nav_neighbor over the document's chapter
// order. A found link is:
//
//   <a class="chapter-nav-prev" href="#PSA.71">← PSA 71</a>
//   <a class="chapter-nav-next" href="#EXO.1">EXO 1 →</a>
//
// An edge is a muted span without a target:
//
//   <span class="chapter-nav-prev disabled" aria-disabled="true">← Previous</span>
//   <span class="chapter-nav-next disabled" aria-disabled="true">Next →</span>
//
// The number is the neighboring chapter ENTRY number, not an index, so
// synthesized chapter 0 and unusual numbering work. Output follows the usual
// HTML fragment rules (NUL when capacity permits, USFX_ERR_HTML_OVERFLOW, length
// untouched on error).
usfx_status usfx_render_chapter_nav(const usfx_doc *doc, uint32_t book_index,
    uint32_t chapter_index, char *out_buffer, uint32_t out_capacity_bytes,
    uint32_t *length_bytes_out, usfx_diag *diag_out);

// ---------------------------------------------------------------------------
// M5.5 — WASM wrappers (declarations will live in src/usfx_wasm.h).
// ---------------------------------------------------------------------------
//
//   uint32_t usfx_wasm_search_query_ptr(void);
//   uint32_t usfx_wasm_search_query_capacity(void);
//   uint32_t usfx_wasm_search(uint32_t query_length_bytes);
//   uint32_t usfx_wasm_search_hit_count(void);
//   uint32_t usfx_wasm_search_truncated(void);       // 0 or 1
//   uint32_t usfx_wasm_render_search_hits(void);
//   uint32_t usfx_wasm_render_book_list(uint32_t selected_book_index);
//   uint32_t usfx_wasm_render_chapter_nav(uint32_t book_index,
//       uint32_t chapter_index);
//   uint32_t usfx_wasm_nav_neighbor(uint32_t book_index, uint32_t chapter_index,
//       int32_t delta);                               // 1 found, 0 edge
//   uint32_t usfx_wasm_nav_book_index(void);
//   uint32_t usfx_wasm_nav_chapter_index(void);
//   uint32_t usfx_wasm_book_index_of_code(uint32_t code_length_bytes);
//   uint32_t usfx_wasm_find_reference(uint32_t reference_length_bytes);
//   uint32_t usfx_wasm_ref_book_index(void);
//   uint32_t usfx_wasm_ref_chapter_index(void);
//   uint32_t usfx_wasm_ref_verse_number(void);
//
// The static 64-byte input region is shared transient scratch: JS writes a
// search query or a raw book code there immediately before the matching call.
// Search hits use the first 1024 * sizeof(usfx_search_hit) = 192,512 bytes of
// the existing 1 MiB HTML region as their caller buffer; fragment output starts
// after that prefix, leaving 856,064 bytes, far above the 110 KiB maximum
// chapter. No M4 arena size changes. The page never sees a hit struct: it calls
// render_search_hits and inserts the returned fragment, then reads
// hit_count/truncated for status.
//
// JS wiring (target ~150 lines):
//   - instantiate/init; copy file into input; compile.
//   - render_book_list(selected) -> insert sidebar.
//   - render_chapter(book, chapter) -> insert chapter.
//   - render_chapter_nav(book, chapter) -> insert chapter navigation.
//   - write query; search(len); render_search_hits() -> insert results.
//   - no delegated click handler for navigation; all result/book/nav links are
//     native anchors resolved by the hash route.
//   - hash "#b=<book>&c=<chapter>"; checkbox toggles "show-notes"; one copy-link
//     button uses navigator.clipboard.writeText(location.href).
// No JS computes book order, search semantics, excerpts, or neighbour targets.

// ---------------------------------------------------------------------------
// M5.6 — Compile-time relationships.
// ---------------------------------------------------------------------------

#ifndef __cplusplus
_Static_assert(USFX_SEARCH_QUERY_BYTES_MAX > 0, "search query limit must be positive");
_Static_assert(USFX_SEARCH_EXCERPT_BYTES_MAX
        >= USFX_SEARCH_QUERY_BYTES_MAX + 2 * USFX_SEARCH_EXCERPT_BEFORE_BYTES,
    "excerpt must fit the largest match plus both context sides");
_Static_assert(USFX_SEARCH_EXCERPT_BEFORE_BYTES < USFX_SEARCH_EXCERPT_BYTES_MAX,
    "excerpt context must leave room for a match");
_Static_assert(USFX_SEARCH_VERSE_BYTES_MAX > USFX_SEARCH_QUERY_BYTES_MAX,
    "verse buffer must fit the query");
_Static_assert(USFX_INDEX_NONE != USFX_BOOK_NONE, "index sentinel must not alias BOOK_NONE");
_Static_assert(sizeof(usfx_search_hit) % sizeof(uint32_t) == 0,
    "search hits must contain only explicit u32-sized fields plus bytes");
_Static_assert(USFX_SEARCH_HITS_PER_PAGE > 0, "a results page must hold hits");
#endif // __cplusplus

#ifdef __cplusplus
}
#endif

#endif // USFX_H
