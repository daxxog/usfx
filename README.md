# usfx

[![CI](https://github.com/daxxog/usfx/actions/workflows/ci.yml/badge.svg)](https://github.com/daxxog/usfx/actions/workflows/ci.yml)

A portable C11 toolset and WebAssembly study reader for Unified Scripture
Format XML (USFX) files — the XML expression of USFM scripture markup
documented at <https://ebible.org/usfx/>.

Design goals, in order: **safety, performance, developer experience**. The
coding style applies
[TIGER STYLE](https://github.com/tigerbeetle/tigerbeetle/blob/main/docs/TIGER_STYLE.md)
to portable C; see [STYLE.md](STYLE.md) for the C adaptation and
[docs/architecture.md](docs/architecture.md) for the full architecture.

## Open in the browser

No install needed — the study reader runs directly in your browser as a
self-contained `wasm32-freestanding` module at:

    https://daxxog.github.io/usfx/

Four Bibles stay simultaneously resident in one fixed **280 MiB** linear memory
(WEB, KJV 2006, 1904 Patriarchal Greek NT, and TAHOT Hebrew MT) alongside an
offline Strong's + BDB lexicon, verse-scoped cross-pane word highlighting,
C-rendered Strong's popups with clickable cross-references, and instant full-text
/ Strong's search.

## Key properties

- **Zero dependencies** — Zig 0.16 is the only toolchain; the USFX XML subset
  parser is hand-written (no expat, no libxml2).
- **Zero allocation in the library** — every API takes caller-provided buffers.
- **No recursion** — nested inline character styles use explicit depth counters
  and state machines.
- **Limits on everything** — depth, attribute count, name length, text-run
  size; all compile-time constants, asserted.
- **Fail fast** — anything outside the USFX XML subset is an error, never
  "best effort". Input passes streaming RFC 3629 UTF-8 validation up front,
  failing with `USFX_ERR_INPUT_NOT_UTF8` plus byte/line/column diagnostics.

## Reader fixtures

The WASM reader keeps four resident documents, selected by
`usfx_wasm_select_slot`:

| Slot | Fixture | Role |
|---|---|---|
| 0 | `eng-web` (WEB) | Full Bible (83 books, incl. Deuterocanon), OT default |
| 1 | `grcbyz` (1904 Patriarchal Greek NT) | Original-language Greek NT pane |
| 2 | `eng-kjv2006` (KJV) | Full Bible with Strong's numbers (66 books), NT default |
| 3 | `hboMT` (TAHOT Hebrew MT) | Original-language Hebrew OT pane (`dir="rtl"`) |

The arena is **280,550,912 bytes** (267.55 MiB) inside **293,601,280 bytes**
(280 MiB) of fixed linear memory. A single shared 24 MiB (`25,165,824`-byte)
staging buffer replaces four per-slot XML input buffers, and `web/app.js`
serializes compilation through a `compileQueue` so all four documents stay
resident simultaneously.

Pane 2 is testament-routed by `usfx_wasm_code_testament` on the reading book:
NT reads slot 1 (Greek), everything else slot 3 (Hebrew). Deuterocanon and
front matter fall through to slot 3 and surface an honest "not in this
translation" note. Psalm titles are emitted as verse 0 (`V-PSA-3-0`) and appear
above verse 1 without special-casing.

### Translation selector & study features

- **Auto** (default) reads New Testament books from KJV and everything else
  from WEB — and keeps WEB's full 83-book canon in the sidebar once loaded so
  deuterocanonical books remain reachable from NT chapters. Explicit **WEB** or
  **KJV** choices override that rule and persist in `localStorage`
  (`usfx-translation`); hashes stay translation-free (`#JHN.3.16`, `#H2222`).
- **eng-web Strong's alignment:** WEB's `<w s>` Strong's tags are partially
  misaligned upstream (e.g., `GEN.1.1` tags "God" `H8064`, `H0430` is absent,
  and OT coverage is ~1/6 of KJV's). Exact verse-scoped matching reports what
  the source claims; switch to **KJV** for clean Strong's alignment across both
  testaments (`grcbyz` and `hboMT` are cleanly tagged).
- **C-owned rendering:** `usfx_render_html` emits `data-v="{n}"` on every
  `<span class="w">` (`data-v="0"` for Psalm `<d>` titles outside verses,
  omitted inside notes), so cross-pane highlights query `[data-v][data-s]`
  directly. Word popups are a complete C-rendered fragment from
  `usfx_render_lexicon_popup` with clickable same-language `#H...`/`#G...`
  cross-reference links.

### Hebrew OT attribution

The tagged Hebrew OT is converted from STEP Bible's TAHOT TSVs by
`scripts/build_hebrew_usfx.zig`. TAHOT is **CC BY 4.0**, copyright Tyndale
House, Cambridge and STEP Bible (<https://stepbible.github.io/STEPBible-Data>),
based on the Leningrad Codex with Qere readings. See [NOTICES.md](NOTICES.md)
and [PROVENANCE.md](PROVENANCE.md) for complete fixture credits and URLs.

## Build and test

Requires [Zig](https://ziglang.org/) 0.16.0 (`zig version`), `curl`, `unzip`,
and optionally Node 22+ for the WASM smoke test.

```sh
# 1. Clean checkout: fetch fixtures and build derived data into cache/
zig run scripts/fetch.zig
zig run scripts/build_lexicon.zig
zig run scripts/build_hebrew_usfx.zig

# 2. Run the gates and build the static site
zig build check                        # Debug C tests (143/0) + wasm + web + zig fmt --check
zig build test -Dsanitize=true         # ASan + UBSan suite (143/0)
zig build test -Doptimize=ReleaseFast  # ReleaseFast suite (143/0)
node scripts/smoke_wasm.mjs            # end-to-end WASM smoke (all 4 slots + lexicon)

# 3. Serve the self-contained 8-file bundle in zig-out/web/ locally
zig build serve -Dport=8080            # open http://127.0.0.1:8080/
```

Without running `scripts/fetch.zig`, `zig build test` still runs all
self-contained unit tests and skips only the cached real-fixture tests.

## Status

- [x] M0 — scaffold, public API contract, test harness
- [x] M1 — tokenizer + SAX-style events + tag tables + RFC 3629 UTF-8 validation
- [x] M2 — record-stream compiler + BCV index
- [x] M3 — renderers (HTML, USFM) + 83/83 differential golden tests + fuzzing
- [x] M4 — WASM (`wasm32-freestanding`) + minimal reader app
- [x] M5 — study app: book-list/search/neighbor/route APIs in C, minimal-JS wiring
- [x] M6 — parallel panes (four resident slots, shared 24 MiB staging input, ABI v1)
- [x] M7 — original-language panes (Greek NT + Hebrew MT) + offline lexicon + C-rendered popups

## Licensing

This codebase is **MIT licensed** ([LICENSE](LICENSE)). Third-party fixture
notices, licenses, and reproducible derivation chains live in
[NOTICES.md](NOTICES.md) and [PROVENANCE.md](PROVENANCE.md).

## Stargazers over time

[![Star History Chart](https://api.star-history.com/svg?repos=daxxog/usfx&type=Date)](https://star-history.com/#daxxog/usfx&Date)
