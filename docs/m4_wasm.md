# M4 — WASM module and minimal reader app

Status: **Phase A approved; Phase B implementation is present.** The API below
matches `src/usfx_wasm.h`, and the wasm/demo/server files described here exist.
The probe measurements below are from Phase A; the shipped ReleaseSafe artifact
is 197,291 bytes (ReleaseFast: 148,160 bytes).

## Goal

Compile the M1–M3 library for `wasm32-freestanding` with no libc, expose a small
C ABI over one fixed linear-memory arena, and ship a static vanilla HTML/JS page
that loads a USFX file, compiles it in WASM, and renders a selected chapter with
the M3 HTML renderer.

## Measured inputs

Both cached fixtures were compiled with the M2 compiler and every chapter was
rendered with the M3 HTML renderer. Measurements are from the host (x86-64,
`-O2`); the WASM probe below shows the same order of magnitude.

| Fixture | Input bytes | Records | Record bytes | Pool bytes | Books | Chapters | Verses | Index bytes | Doc total | Max chapter HTML |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| eng-webbe | 19,014,106 | 3,079,141 | 24,633,128 | 29,870,996 | 83 | 1,405 | 38,058 | 650,536 | 55,154,660 | 109,885 |
| eng-web | 18,896,172 | 3,058,010 | 24,464,080 | 29,692,944 | 83 | 1,405 | 38,058 | 650,536 | 54,807,560 | 110,106 |

`Index bytes` is books × sizeof(`usfx_book_entry`) + chapters ×
sizeof(`usfx_chapter_entry`) + verses × sizeof(`usfx_verse_entry`).

The largest chapter render is ~107 KiB, so a 1 MiB HTML buffer is nearly 10×
headroom. The whole document is ~52.6 MiB; the input is ~18.1 MiB.

## WASM probe (verified, experiments in the temp directory only)

Zig 0.16 was not built with libFuzzer, but it does produce freestanding WASM
correctly:

```
zig cc -target wasm32-freestanding -O2 -nostdlib \
  -Wl,--no-entry \
  -Wl,--initial-memory=109051904 -Wl,--max-memory=109051904 \
  -Wl,-z,stack-size=262144 \
  -Isrc -Isrc/wasm_include \
  src/wasm_main.c src/wasm_runtime.c src/usfx.c src/tags.c src/parser.c \
  src/stream.c src/render_common.c src/render_html.c src/render_usfm.c \
  -o usfx.wasm
```

Verified facts:

- `__attribute__((export_name("name")))` produces the export without any
  `-Wl,--export=` flags. Only the annotated functions are exported; memory is
  exported by default from `zig cc`.
- The freestanding target has no `<string.h>` or `<assert.h>`. A tiny
  `src/wasm_include/` shim (declarations only) plus `src/wasm_runtime.c`
  (`memcpy`, `memset`, `memcmp`, `memchr`, `strlen`, `strcmp`, `__assert_fail`)
  makes the whole library link with `-nostdlib`.
- A probe with the proposed arena compiled to **177,791 bytes at `-O2`** and
  **35,806 bytes at `-Os`**, with assertions active; both exported `memory` and
  the requested functions. Compile of the 19 MB fixture in Node took **322 ms**
  at `-Os` including assertions.
- The Zig build API can do the same without a shell driver:
  `b.createModule(.{ .target = wasm32-freestanding, .link_libc = false,
  .root_source_file = null })`, `addCSourceFiles`, `addExecutable`,
  `exe.entry = .disabled`, `exe.export_memory = true`,
  `exe.initial_memory`/`exe.max_memory`/`exe.stack_size`.

## Memory model

**One fixed arena. No growth. Fail fast.** WebAssembly memory can be grown by
the embedder, but growth after compile would make failure timing unpredictable,
can detach existing JS views, and violates the fixed-limit style used everywhere
else. A document that does not fit gets a precise status code, not an
out-of-memory abort halfway through a chapter.

Proposed limits:

| Region | Constant | Size |
|---|---|---:|
| Input bytes copied by JS | `USFX_WASM_INPUT_BYTES_MAX` | 24 MiB = 25,165,824 |
| `usfx_record` array | `USFX_WASM_RECORDS_MAX` × 8 | 4,194,304 records = 33,554,432 |
| Pool | `USFX_WASM_POOL_BYTES_MAX` | 40 MiB = 41,943,040 |
| Books | `USFX_WASM_BOOKS_MAX` × 28 | 256 = 7,168 |
| Chapters | `USFX_WASM_CHAPTERS_MAX` × 28 | 4,096 = 114,688 |
| Verses | `USFX_WASM_VERSES_MAX` × 16 | 65,536 = 1,048,576 |
| HTML output | `USFX_WASM_HTML_BYTES_MAX` | 1 MiB = 1,048,576 |
| **Arena total** | `USFX_WASM_ARENA_BYTES` | **102,882,304** (98.12 MiB) |
| **Linear memory** | `USFX_WASM_MEMORY_BYTES` | **159,383,552** (152 MiB since the two-slot milestone; see docs/lexicon.md and src/usfx_wasm.h) |

The 5.88 MiB between arena and memory covers the parser's 16 KiB static text
scratch, the renderer's 16 KiB attribute scratch, static tables, the `usfx_doc`,
and a 256 KiB WASM stack.

Headroom against the measured fixtures: records 36%, pool 34%, input 32%,
chapters 2.9×, verses 1.7×. The M4 brief suggested planning for ~2× the
eng-webbe figures: the arena is ~1.9× the measured whole-document bytes and the
pool/record regions carry ~35% headroom; the two cached full-Bible fixtures
measure within 1% of each other, so I sized against the measured maximum rather
than a blind 2×. If a larger reference fixture exists, raise the pool/record
constants before freezing this ABI. Larger translations fail with
`USFX_ERR_RECORD_OVERFLOW`, `USFX_ERR_POOL_OVERFLOW`,
`USFX_ERR_BOOK_OVERFLOW`, `USFX_ERR_CHAPTER_OVERFLOW`, or
`USFX_ERR_VERSE_OVERFLOW` from the M2 compiler; the JS page displays the status
string and diagnostic.

The arena is one static object:

```c
typedef struct usfx_wasm_arena {
    uint8_t input[USFX_WASM_INPUT_BYTES_MAX];
    usfx_record records[USFX_WASM_RECORDS_MAX];
    char pool[USFX_WASM_POOL_BYTES_MAX];
    usfx_book_entry books[USFX_WASM_BOOKS_MAX];
    usfx_chapter_entry chapters[USFX_WASM_CHAPTERS_MAX];
    usfx_verse_entry verses[USFX_WASM_VERSES_MAX];
    char html[USFX_WASM_HTML_BYTES_MAX];
} usfx_wasm_arena;
```

The compiler's `usfx_compile_buffers` and `usfx_doc` point into it. The
renderer's output goes to `html`. The input region is separate from the doc, so
the original bytes remain available but are never read by the renderers.

`usfx_wasm_init()` returns `USFX_WASM_ABI_VERSION` and is idempotent; there is
no allocation to initialize.

## Proposed `src/usfx_wasm.h` (declarations only, not created yet)

```c
#ifndef USFX_WASM_H
#define USFX_WASM_H

#include <stdint.h>

// ABI version returned by usfx_wasm_init.
#define USFX_WASM_ABI_VERSION 1u

// One fixed arena, one fixed linear memory. See docs/m4_wasm.md.
#define USFX_WASM_INPUT_BYTES_MAX (24u * 1024u * 1024u)
#define USFX_WASM_RECORDS_MAX (4u * 1024u * 1024u)
#define USFX_WASM_POOL_BYTES_MAX (40u * 1024u * 1024u)
#define USFX_WASM_BOOKS_MAX 256u
#define USFX_WASM_CHAPTERS_MAX 4096u
#define USFX_WASM_VERSES_MAX 65536u
#define USFX_WASM_HTML_BYTES_MAX (1u * 1024u * 1024u)

#define USFX_WASM_STACK_BYTES (256u * 1024u)
#define USFX_WASM_STATIC_BYTES_MAX (64u * 1024u)

#define USFX_WASM_ARENA_BYTES 102882304u
#define USFX_WASM_MEMORY_BYTES (104u * 1024u * 1024u)

// Returned by usfx_wasm_render_chapter when an index cannot be valid. It is
// not a usfx_status value; the JS boundary checks it explicitly.
#define USFX_WASM_STATUS_BAD_INDEX 0xFFFFFFFFu

// Every function below is exported with __attribute__((export_name("...")))
// on the definition in src/wasm_main.c.

uint32_t usfx_wasm_init(void);              // returns USFX_WASM_ABI_VERSION
uint32_t usfx_wasm_arena_bytes(void);
uint32_t usfx_wasm_memory_bytes(void);

uint32_t usfx_wasm_input_ptr(void);         // linear-memory address
uint32_t usfx_wasm_input_capacity(void);

// length_bytes must be <= usfx_wasm_input_capacity(); otherwise
// USFX_ERR_INPUT_TOO_LARGE is returned without reading.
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

uint32_t usfx_wasm_render_chapter(uint32_t book_index, uint32_t chapter_index);
uint32_t usfx_wasm_html_ptr(void);
uint32_t usfx_wasm_html_length(void);

#endif // USFX_WASM_H
```

### Export-surface decisions

- **Individual wrappers, not one table query.** The API is ~20 tiny functions.
  A packed table would require an extra result region and `DataView` decoding in
  JS; the wrapper code is a few bytes each and keeps the JS obvious.
- **Pointer/length pairs, not packed `uint64_t`.** WASM i64 exports become
  BigInt in JS; two stateless `uint32_t` calls (`..._ptr`, `..._length`) are
  smaller and easier to use. Strings are UTF-8 bytes; JS decodes with
  `TextDecoder`.
- **No `usfx_doc` accessor.** The doc is internal static state; the wrapper
  queries are the ABI.
- **Bounds at the JS boundary.** The library asserts on bad indices, but a web
  caller should not trap the module. Wrappers validate:
  `book_id` returns `USFX_BOOK_NONE` (0), code ptr/length and chapter/verse
  counts return 0, `chapter_number` returns 0, and `render_chapter` returns
  `USFX_WASM_STATUS_BAD_INDEX`. Valid C callers keep the M2 assertion model.
- **Status strings are exported** so JS can show the exact library message
  instead of duplicating the status enum.
- **`usfx_wasm_init` is minimal** (ABI version only); the arena is zeroed by the
  loader and needs no heap initialization.

## Entry and loading flow (no WASM allocations after init)

```js
const instance = await WebAssembly.instantiateStreaming(fetch("usfx.wasm"), {});
const api = instance.exports;
if (api.usfx_wasm_init() !== 1) throw new Error("usfx ABI mismatch");

const capacity = api.usfx_wasm_input_capacity();
const bytes = new Uint8Array(await file.arrayBuffer());
if (bytes.length > capacity) { showError("file too large"); return; }
new Uint8Array(api.memory.buffer, api.usfx_wasm_input_ptr(), bytes.length).set(bytes);

const status = api.usfx_wasm_compile(bytes.length);
if (status !== 0) { showError(api, status); return; }

// book picker
for (let i = 0; i < api.usfx_wasm_book_count(); i++) {
  const code = readString(api, api.usfx_wasm_book_code_ptr(i),
                          api.usfx_wasm_book_code_length(i));
  addBookOption(i, code);
}

// chapter render
if (api.usfx_wasm_render_chapter(bookIndex, chapterIndex) !== 0) { showError(); return; }
const html = readString(api, api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
chapterElement.innerHTML = html;
```

`readString` constructs a `Uint8Array` over the fixed memory and decodes UTF-8.
The wasm memory never grows, so views remain valid.

## Build wiring

- New `src/wasm_include/assert.h` and `src/wasm_include/string.h`: declaration
  shims for freestanding C; no libc implementation.
- New `src/wasm_runtime.c`: `memcpy`, `memset`, `memcmp`, `memchr`, `strlen`,
  `strcmp`, `__assert_fail` (`__builtin_trap`).
- New `src/wasm_main.c`: arena, static doc/diag, exported wrappers.
- `build.zig` gains `wasm` and `web` steps using the Zig build API (verified in
  a temp project):

```zig
const wasm_target = b.resolveTargetQuery(.{ .cpu_arch = .wasm32, .os_tag = .freestanding });
const module = b.createModule(.{
    .target = wasm_target,
    .optimize = wasm_optimize, // default .ReleaseSafe; see open questions
    .link_libc = false,
    .root_source_file = null,
});
module.addIncludePath(b.path("src"));
module.addIncludePath(b.path("src/wasm_include"));
module.addCSourceFiles(.{ .files = wasm_sources, .flags = &wasm_flags });
const wasm = b.addExecutable(.{ .name = "usfx", .root_module = module });
wasm.entry = .disabled;
wasm.export_memory = true;
wasm.initial_memory = USFX_WASM_MEMORY_BYTES;
wasm.max_memory = USFX_WASM_MEMORY_BYTES;
wasm.stack_size = 256 * 1024;
```

`zig build wasm` installs `zig-out/usfx.wasm`; `zig build web` also installs
`web/index.html`, `web/app.js`, and `web/books.js` into `zig-out/web/`.
Optimization: **ReleaseSafe by default** (assertions remain active; the probe
was 178 KB at `-O2`). `-Dwasm-optimize=ReleaseFast` is available for a smaller,
assertion-free build after profiling.

## Demo page

Files: `web/index.html`, `web/app.js`, `web/books.js` (static code→English-name
map), plus CSS in `index.html`. No framework and no JS build step.

- `<input type="file" accept=".xml">` is the primary load path.
- On startup, try `fetch("fixture.usfx.xml")` for the local-server path; if it
  404s, leave the file picker as the only action.
- Book select: code plus English name from `books.js` (`1CH — 1 Chronicles`);
  unknown/OTHER fall back to the raw code.
- Chapter select: chapter numbers from `usfx_wasm_chapter_number`.
- Render on change; insert the returned fragment into a `<div id="chapter">`.
- Footnote toggle: a checkbox toggles a `show-notes` class; CSS hides
  `.note` by default and shows it when enabled. The notes are already inline in
  the fragment (M3), so this is presentation-only.
- A status area shows `usfx_wasm_status_string` plus `line:column`/offset and
  element name on failure.
- Minimal CSS maps the M3 classes (`.p`, `.q1`, `.mt`, `.s`, `.table`, `.note`,
  `.verse`, `.milestone`, `.fig`) to a readable layout.

## Fixture, CORS, and the local server

Checked live:

```
curl -sI https://ebible.org/Scriptures/eng-webbe_usfx.zip
  HTTP/2 200, application/zip, 3,375,125 bytes
  access-control-allow-methods / allow-headers present
  access-control-allow-origin: NOT present
https://ebible.org/Scriptures/eng-webbe_usfx.xml -> HTTP 404
```

The zip is cross-origin blocked for browser `fetch` (no ACAO) and would need an
in-browser unzip dependency anyway. The direct XML URL does not exist.

Decision: **do not fetch from ebible.org at runtime and do not bundle a 19 MB
fixture.** The primary path is a local file picker; the convenience path is a
small local server that serves `cache/webbe/eng-webbe_usfx.xml` same-origin as
`/fixture.usfx.xml`. `cache/` is gitignored and already populated by
`scripts/fetch.zig`.

Proposed `scripts/serve.zig`:
- Serve `zig-out/web/` at `/` (`index.html`, `app.js`, `books.js`, `usfx.wasm`).
- Serve `cache/webbe/eng-webbe_usfx.xml` at `/fixture.usfx.xml`.
- MIME types: `text/html`, `text/javascript`, `application/wasm`,
  `application/xml`, `text/css`; UTF-8 charset for text.
- Bind `127.0.0.1:8080`; no directory traversal; 404 for anything else.
- Usage: `zig build web && zig run scripts/serve.zig`, then open
  `http://127.0.0.1:8080/`.

A pure `file://` load cannot work reliably in Chrome because `fetch` of the
wasm/module is blocked; the server is part of the demo, not an optional extra.

## Open questions

1. **Optimization mode:** keep `ReleaseSafe` (assertions, 178 KB, compile
   ~322 ms at `-Os` in the probe) or switch to `ReleaseFast` (smaller/faster,
   assertions compiled out)? I recommend ReleaseSafe until profiling proves the
   parser is the bottleneck; the page can then request a `wasm-optimize` build.
2. **Arena size:** 104 MiB of linear memory is allocated at instantiation. Is
   that acceptable on low-end phones? A growable 32→128 MiB policy would reduce
   idle memory but loses fail-fast and can detach views. I recommend fixed 104
   MiB; reducing the pool to 32 MiB would save 8 MiB but gives only 7% headroom
   over the measured 29.9 MiB.
3. **Input ceiling:** 24 MiB fits both cached Bibles (~19 MiB) with 26%
   headroom. Some translations may exceed it; is `USFX_ERR_INPUT_TOO_LARGE` at
   the JS boundary acceptable, or should the input region be 32 MiB?
4. **Bad-index sentinel:** `USFX_WASM_STATUS_BAD_INDEX = 0xFFFFFFFF` avoids
   trapping, but it is not a `usfx_status`. Should the wasm header define a
   small separate error enum instead?
5. **Book names:** the demo carries a static code→English-name map. Should the
   library expose names later (M5 metadata), or is presentation data better
   left to the page?
6. **Verse numbers in the page:** the chapter fragment contains verse spans, but
   no verse picker. Is a verse list needed for this milestone, or is
   book/chapter enough?
7. **Server scope:** `scripts/serve.zig` serving only the built demo and the
   cached fixture is enough, or should it also serve arbitrary files from
   `cache/` for experiments?
