# Architecture

One document, one pass, many projections. This is the whole system:

```mermaid
flowchart TD
    xml[".usfx.xml (UTF-8)"] --> parse["usfx_parse — M1 tokenizer (UTF-8, closed vocabulary, explicit depth stack)"]
    parse --> compile["usfx_compile — M2 compiler (fixed-width records, byte pool, BCV index)"]
    compile --> doc["usfx_doc (caller buffers only; zero allocation)"]

    subgraph projections["Pure Projections"]
        html["usfx_render_html — M3 chapter HTML + data-v"]
        usfm["usfx_render_usfm — M3 book USFM 3.0"]
        search["usfx_search — M5 bounded verse hits"]
        hits["usfx_render_search_hits — M5 paged hits + lexicon card"]
        books["usfx_render_book_list — M5 encounter-order accordion nav"]
        nav["usfx_nav_neighbor — M5 cross-book prev/next"]
        route["usfx_route — M5 mutable hash router"]
        popup["usfx_render_lexicon_popup — M7 word popup HTML"]
    end

    lex["lexicon.bin (Strong's + BDB)"] -.-> hits
    lex -.-> popup

    doc --> html
    doc --> usfm
    doc --> search
    doc --> hits
    doc --> books
    doc --> nav
    doc --> route

    projections --> wasm["wasm_main.c — fixed 280 MiB linear memory (4 slots + shared 24 MiB input + lexicon)"]
    wasm --> app["web/app.js — wiring only (fetch, compileQueue, innerHTML, hash routing, CSS toggles)"]
```

## Resident slots

```mermaid
flowchart LR
    subgraph arena["Fixed 280 MiB WASM Linear Memory (280,550,912-byte Arena)"]
        input["Shared Input Staging (24 MiB via compileQueue)"]
        s0["Slot 0: WEB (83 books, OT + Deuterocanon)"]
        s2["Slot 2: KJV (66 books, NT default)"]
        s1["Slot 1: grcbyz (Greek NT, LTR)"]
        s3["Slot 3: hboMT (Hebrew OT, RTL)"]
        lexbin["Global Lexicon (8 MiB, Strong's + BDB)"]
    end

    s0 --> pane1["Pane 1: Reading Bible"]
    s2 --> pane1
    s1 --> pane2["Pane 2: Original Language (usfx_wasm_code_testament)"]
    s3 --> pane2
    lexbin -.-> pane1
    lexbin -.-> pane2
```

The arena holds four disjoint document regions, one shared 24 MiB staging input
buffer (25,165,824 bytes), plus one global lexicon: slot 0 = eng-web (WEB full
Bible), slot 1 = grcbyz (1904 Patriarchal Greek NT), slot 2 = eng-kjv2006 (KJV
full Bible with Strong's numbers), slot 3 = hboMT (TAHOT Hebrew MT). Arena =
280,550,912 bytes (267.55 MiB); linear memory = 293,601,280 bytes (280 MiB).
All four documents remain resident simultaneously. The selected slot governs
every document-aware export; the lexicon is shared. `usfx_wasm_code_testament`
keeps both the which-translation and the pane-2 original-language decision in C
so the page only executes it.

The WASM ABI stays at version 1 with 63 exports, adding
`usfx_wasm_popup_scratch_ptr`, `usfx_wasm_popup_scratch_capacity`, and
`usfx_wasm_render_lexicon_popup` backed by a 256-byte staging scratch.

The page's Translation select chooses Auto (NT from slot 2, everything else from
slot 0), WEB, or KJV; an explicit choice persists in localStorage under
`usfx-translation`. Hash routes remain translation-free. Search targets the
reading slot, so a Strong's query follows the chosen Bible's tagging. Startup
compiles the entry book's slot first, then invisibly background-loads the other
full Bible plus both original-language slots (1 Greek NT, 3 Hebrew OT); a
testament crossing during that window shows a loading state, never a fallback.
Pane 2 routes by the reading book's testament: NT -> slot 1, otherwise slot 3;
its host switches to `dir="rtl"` when the loaded language code is `hbo`. Psalm
titles render as verse 0 (e.g. `V-PSA-3-0`) above verse 1.

`usfx_render_html` emits `data-v="{n}"` on each `<span class="w">`; Psalm `<d>`
titles outside verses use `data-v="0"` (aligning KJV titles with Hebrew MT verse
0) and words inside notes omit it. Cross-pane highlights query `[data-v][data-s]`
directly instead of walking sibling spans, recovering the 10-18% of nested words
in `<wj>`, `<nd>`, `<q>`, `<add>`, `<d>`, and `<bdit>` that were missed. Word
popups are a complete C-rendered fragment from `usfx_render_lexicon_popup`, with
clickable same-language `#H...`/`#G...` lexicon-ref links; JS only inserts it.

The tagged Hebrew OT fixture is generated offline from STEP Bible's TAHOT TSVs
(`scripts/build_hebrew_usfx.zig`); it is CC BY 4.0, copyright Tyndale House,
Cambridge and STEP Bible (<https://stepbible.github.io/STEPBible-Data>), based on
the Leningrad Codex with Qere readings. The converter emits one paragraph per
verse (TAHOT has no paragraph data) and skips alternate-manuscript rows. It is
verified by a real-fixture compile test before any slot wiring.

## Invariants that hold across every layer

- **No dynamic allocation.** Every API takes caller buffers; overflow is a
  precise error code, never silent growth or truncation.
- **No recursion.** Nesting is an explicit depth counter everywhere
  (tokenizer, compiler, renderers, search).
- **Zero dependencies.** C11 + compiler builtins; Zig is the only toolchain.
  The WASM build is freestanding with a handful of libc replacements.
- **Fail fast, assert the contract.** Programmer errors (bad indices, NULL
  callbacks) assert and crash. Data errors (malformed input, unknown names,
  limits exceeded) return a `usfx_status` with diagnostics.
- **Expected outcomes are not errors.** A search that finds nothing returns
  `USFX_OK` with zero hits; an edge chapter has no neighbour and says so.

## Why the record stream is the center

Everything downstream is a pure function over `usfx_doc`. The HTML renderer,
the USFM renderer, search, and the book list never look at the original XML —
if a projection needs something the stream does not carry, the stream is wrong
and gets fixed once, for every consumer. That is also what makes the WASM
build trivial: compile once in linear memory, render many times, no hidden
state.

## Testing strategy

- `zig build check` is the unified gate: C tests, WASM build, web build, and
  `zig fmt --check` in one command. The C suite is 143 tests, 0 failures,
  0 skipped across Debug, `-Dsanitize=true`, and `-Doptimize=ReleaseFast`.
- Unit suites per layer with exact fixture expectations (byte-level layouts,
  exact event sequences, exact fragments), including streaming RFC 3629 UTF-8
  validation with byte/line/column diagnostics and short-BOM, depth-0 CDATA,
  language-code scope, and `usfm_level` overflow cases.
- A differential golden: compile eBible's eng-web USFX, render each book as
  USFM, compare against eBible's own USFM under a documented normalization set
  (83/83 books match). This is the proof that the model preserves the text.
- libFuzzer-shaped fuzz target over `usfx_compile` (mutational driver on hosts
  without the libFuzzer runtime), plus mutation fuzzing under ASan/UBSan.
- Node smoke test drives the built `.wasm` end to end (compile, render,
  search) so browser correctness does not depend on manual testing alone.

## Design lineage

TIGER STYLE (safety, performance, developer experience) adapted to C in
[STYLE.md](../STYLE.md). The format itself is documented at
<https://ebible.org/usfx/>; the vocabulary is derived from the official
`usfx.xsd`. Haiola's behavior was used as a reference for rendering and
validation conventions, never as copied code (it is CPL/LGPL; this tree is
MIT).
