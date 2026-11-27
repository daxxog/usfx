# STYLE.md — TIGER STYLE applied to C
#
# Adapted from https://github.com/tigerbeetle/tigerbeetle/blob/main/docs/TIGER_STYLE.md
# for this codebase. Design goals, in order: safety, performance, developer
# experience. Style is design; readability is table stakes.

## Safety

- **Simple, explicit control flow.** No recursion, ever. Nested USFX elements
  (character styles can nest arbitrarily) are handled with an explicit depth
  counter and a state machine, bounded by a compile-time limit.
- **Put a limit on everything.** Every count, length, depth, and size has a
  compile-time limit (`USFX_*_MAX` in src/usfx.h). Exceeding a limit is a
  precise error code, not silent truncation. Limits must assert against each
  other via `_Static_assert` so the design holds before the program runs.
- **Explicitly-sized integer types.** `uint32_t` for sizes, offsets, counts,
  and vocabulary IDs; `uint64_t` only where a product could overflow 32 bits.
  No `size_t`, `int`, or `long` in the public API or internal bookkeeping
  except where a C library function forces it (assert on the conversion).
- **Assertions detect programmer errors; status codes report data errors.**
  - A violated precondition, postcondition, or invariant is a bug: `assert`
    and crash. Examples: NULL handlers, a table index out of enum range,
    a limit exceeded after being validated.
  - Malformed or unexpected *input* is expected: return a precise
    `usfx_status` and fill `usfx_diag` (line, column, byte offset, element).
- **Assert everything, at least twice per function on average.** Assert the
  positive space you expect AND the negative space you do not expect —
  unknown tags are an error, not a fallback. Pair assertions across the
  valid/invalid boundary: validate data on ingest and again before emit.
- **Split compound conditions** into nested `if`/`else` so every branch is
  visibly handled. Every `if` should have a considered `else`. State
  invariants positively: `if (index < count)`, not `if (index >= count)`.
- **All errors must be handled.** No unchecked returns in the entire
  codebase, including test code.
- **Zero allocation after startup.** The library performs no dynamic
  allocation at all: buffer-passing APIs, fixed static scratch, caller-owned
  output. This makes WASM trivial and use-after-free impossible.
- **Zero dependencies.** No third-party C libraries; Zig is the only tool.
  USFX's XML grammar is small and closed — we own the tokenizer.
- **Fail fast on the undocumented.** The parser accepts exactly the USFX XML
  subset; anything else is an error with a diagnostic, never best-effort.

## Performance

- Sketch the four resources (network, disk, memory, CPU) before coding.
- Zero-copy spans: text without entities points into the input buffer; only
  entity-bearing runs use bounded scratch storage.
- One pass: parse, index, and validate in a single scan. No lookahead beyond
  one tag. No backtracking.
- Linear scans over a closed vocabulary beat hashing: element/attribute
  lookup is a switch on first byte plus length, not a hash table.
- Give the CPU long straight runs: batch events, avoid per-byte function
  calls in hot loops, keep helper functions pure so state stays in registers.

## Developer experience

- **Get the nouns and verbs right.** `book_count`, `verse_count_max`,
  `offset_bytes` — units and qualifiers go last, most significant word first.
- No abbreviations. Related names get the same length (`source`/`target`,
  not `src`/`dest`) so derived names line up.
- Comments are prose: sentences that say **why**, not what. A comment that
  cannot explain a decision is noise; delete it or write the real reason.
- `main` (or the file's purpose) first; details below. Order matters.
- Callbacks go last in parameter lists. Explicitly pass options; never rely
  on defaults you did not write down.
- **Formatting**: 4-space indent, hard 100-column limit, `zig fmt` for all
  .zig files, clang-format for C. Braces on every `if`, even single-line.
- **Function shape**: hard limit 70 lines. Push `if`s up and `for`s down —
  one function owns control flow; helpers are branch-free and pure.
- Every function answers: what are my inputs, what do I guarantee, what can
  fail and how is that reported? If the answer needs more than the
  declaration and a comment, split the function.
- **Descriptive commit messages** that inform and delight; the next reader
  starts from `git log`.
- Tests are exhaustive: valid data, invalid data, and valid data pushed past
  every limit. The fuzz corpus grows from every bug found.
