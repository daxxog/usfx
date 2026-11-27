# Provenance

What is authored here, where external data comes from, and how every runtime
artifact is reproduced from a clean checkout.

## Authored source tree

Everything committed to this repository (`src/`, `test/`, `web/`, `scripts/`,
`docs/`, `build.zig`, `STYLE.md`) is authored from scratch in portable C11,
Zig 0.16, and vanilla JS/HTML with zero third-party runtime dependencies.

## External fixtures (re-fetched on demand, never committed)

`scripts/fetch.zig` downloads every third-party fixture into the gitignored
`cache/` directory:

| Resource | Upstream URL | Role | License |
|---|---|---|---|
| `usfx.xsd` | `https://ebible.org/usfx.xsd` | USFX schema reference | SIL/EBT/eBible.org (LGPL/CPL) |
| `eng-web_usfx.zip` | `https://ebible.org/Scriptures/eng-web_usfx.zip` | Slot 0 (WEB full Bible, 83 books) | Public Domain |
| `eng-webbe_usfx.zip` | `https://ebible.org/Scriptures/eng-webbe_usfx.zip` | Real-fixture compiler & USFM test | Public Domain |
| `eng-webbe_usfm.zip` | `https://ebible.org/Scriptures/eng-webbe_usfm.zip` | 83-book USFM differential golden | Public Domain |
| `eng-web_usfm.zip` | `https://ebible.org/Scriptures/eng-web_usfm.zip` | WEB USFM archive | Public Domain |
| `grcbyz_usfx.zip` | `https://eBible.org/Scriptures/grcbyz_usfx.zip` | Slot 1 (1904 Patriarchal Greek NT) | Public Domain |
| `eng-kjv2006_usfx.zip` | `https://ebible.org/Scriptures/eng-kjv2006_usfx.zip` | Slot 2 (KJV 2006 with Strong's, 66 books) | Public Domain |
| `TAHOT_*.txt` (4 parts) | `https://raw.githubusercontent.com/STEPBible/STEPBible-Data/master/Translators%20Amalgamated%20OT%2BNT/...` | Input for Slot 3 (Hebrew MT OT) | CC BY 4.0 (Tyndale House / STEP Bible) |
| `StrongsGreek.zip` | `https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/StrongsGreek.zip` | Primary Greek Strong's entries | Public Domain (CrossWire) |
| `StrongsHebrew.zip` | `https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/StrongsHebrew.zip` | Primary Hebrew Strong's entries | Public Domain (CrossWire) |
| `BDBGlosses_Strongs.zip` | `https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/BDBGlosses_Strongs.zip` | Scholarly Hebrew BDB glosses | Public Domain (CrossWire) |
| `AbbottSmith.zip` | `https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/AbbottSmith.zip` | Scholarly Greek source (reserved) | Public Domain (CrossWire) |
| `osis-hebrew.xml` / `osis-greek.xml` | `https://raw.githubusercontent.com/openscriptures/strongs/master/...` | Offline differential validation witness only | OpenScriptures |

## Reproducible derivation chain

From a clean checkout with Zig 0.16.0, `curl`, `unzip`, and Node 22+:

```sh
zig run scripts/fetch.zig               # download raw fixtures into cache/
zig run scripts/build_lexicon.zig       # -> cache/lexicon/lexicon.bin (+ differences.txt)
zig run scripts/build_hebrew_usfx.zig   # -> cache/hebrew/hboMT_usfx.xml
zig build check                         # Debug tests (143/0) + usfx.wasm + zig-out/web/ + zig fmt
zig build test -Dsanitize=true          # ASan + UBSan suite (143/0)
zig build test -Doptimize=ReleaseFast   # ReleaseFast suite (143/0)
node scripts/smoke_wasm.mjs             # end-to-end WASM smoke across all 4 slots + lexicon
```

- **`cache/lexicon/lexicon.bin`** is derived deterministically from the
  CrossWire Sword modules by `scripts/build_lexicon.zig` and validated by
  `test/test_lexicon.c`. See `docs/lexicon.md` for the exact binary layout.
- **`cache/hebrew/hboMT_usfx.xml`** is derived deterministically from the four
  TAHOT TSV files by `scripts/build_hebrew_usfx.zig` (39 books, 929 chapters,
  23,261 verses, English-primary refs, Psalm titles as verse 0, Qere readings).
- **`zig-out/web/`** is the self-contained 8-file static bundle (`index.html`,
  `app.js`, `usfx.wasm`, `lexicon.bin`, and the four USFX XML files) deployed
  verbatim to GitHub Pages by `.github/workflows/ci.yml`.
- **This repository is derived too.** `scripts/public-export.sh` materializes
  this public tree from the private development repository; changes flow from
  the source tree through that export script.
