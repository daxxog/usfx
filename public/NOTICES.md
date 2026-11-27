# Notices

The code and documentation in this repository are MIT licensed (`LICENSE`).
Third-party scripture texts, lexicons, and reference specifications are **not**
committed to this repository — `scripts/fetch.zig` downloads them on demand into
the gitignored `cache/` directory, and the GitHub Actions deployment bundles the
runtime artifacts into the published static site. This file records their
origins and licenses.

## STEP Bible — TAHOT (Translators Amalgamated Hebrew OT)

- **Title:** Translators Amalgamated Hebrew OT (TAHOT), Leningrad Codex with
  Qere readings and Strong's tagging.
- **Copyright:** © Tyndale House, Cambridge and STEP Bible.
- **License:** Creative Commons Attribution 4.0 International (**CC BY 4.0**),
  which permits inclusion in software and web distributions with attribution.
- **Source:** <https://stepbible.github.io/STEPBible-Data> (four TSV parts under
  `Translators Amalgamated OT+NT/`, fetched by `scripts/fetch.zig` and converted
  to USFX by `scripts/build_hebrew_usfx.zig`).
- **Attribution:** Carried in the deployed web application footer
  (`web/index.html`), `README.md`, `scripts/fetch.zig`, and
  `scripts/build_hebrew_usfx.zig`.

## eBible.org scripture fixtures

Downloaded on demand by `scripts/fetch.zig` from <https://ebible.org/>:

- **World English Bible (`eng-web` and `eng-webbe`):** Public Domain (no
  copyright). Used as the full-Bible Old Testament + Deuterocanon reader fixture
  and the USFM round-trip differential fixture.
- **1904 Patriarchal Greek New Testament (`grcbyz`):** Public Domain (Haiola
  USFX regeneration from eBible.org). Used as the Greek NT parallel pane.
- **King James Version 2006 (`eng-kjv2006`):** Public Domain (with Strong's
  numbers). The UK Crown letters patent is noted for provenance only; the USFX
  text itself is public domain. Used as the New Testament default pane.

## CrossWire Sword lexicon modules and OpenScriptures validation witnesses

Downloaded on demand by `scripts/fetch.zig` and compiled into `lexicon.bin` by
`scripts/build_lexicon.zig`:

- **James Strong**, *Strong's Exhaustive Concordance* (1890/1894, Public Domain),
  packaged by CrossWire (`StrongsGreek`, `StrongsHebrew`).
- **Brown–Driver–Briggs**, *A Hebrew and English Lexicon of the Old Testament*
  (1906, Public Domain), packaged by CrossWire (`BDBGlosses_Strongs`).
- **G. Abbott-Smith**, *A Manual Greek Lexicon of the New Testament*
  (1922/1923, Public Domain), packaged by CrossWire (`AbbottSmith`; fetched for
  future curated mapping).
- **OpenScriptures Strong's OSIS** (`StrongHebrewG.xml`, `strongsgreek.xml`):
  used as an offline differential validation witness only (`differences.txt`)
  and never shipped in `lexicon.bin` or the deployed site.

## USFX schema and Haiola reference

- **USFX XML Schema (`usfx.xsd`):** Copyright SIL / EBT / eBible.org (LGPL or
  CPL; <https://ebible.org/usfx/>). Tag tables in `src/tags.c` are derived from
  the publicly documented schema; no LGPL/CPL source or data files are vendored
  in this repository.
- **Haiola:** Used strictly as a behavioral reference for rendering and
  validation conventions; zero code is copied from Haiola.
