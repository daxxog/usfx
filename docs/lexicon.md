# Offline lexicon — Phase A findings and draft contract

Status: **Phase B implemented.** The builder is `scripts/build_lexicon.zig`, the
blob contract is `src/lexicon.h`, and the WASM/native integration is live. The
scholarly Greek table is structurally present but deliberately empty pending a
curated Abbott-Smith mapping.

The user-facing goal is a popup with:

1. a primary Strong's definition,
2. an optional scholarly layer (BDB for Hebrew, Abbott-Smith for Greek),
3. the existing external StudyBible link as the fallback.

The data is public-domain dictionary content packaged by CrossWire. The
OpenScriptures OSIS files are a validation witness only and are never shipped.

## Source provenance

| Source | URL | Date / version | Use |
|---|---|---|---|
| StrongsGreek | `https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/StrongsGreek.zip` | Dec 2023; module v2.0 (2023-11-23) | primary Greek |
| StrongsHebrew | `https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/StrongsHebrew.zip` | module v1.2, files dated 2013-07-16 | primary Hebrew |
| AbbottSmith | `https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/AbbottSmith.zip` | module v4.1 (2022-08-17) | scholarly Greek |
| BDBGlosses_Strongs | `https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/BDBGlosses_Strongs.zip` | module v1.1 (2012/2015 build) | scholarly Hebrew |
| OSIS Hebrew | `https://raw.githubusercontent.com/openscriptures/strongs/master/hebrew/StrongHebrewG.xml` | fetched 2026-11-14 | witness only |
| OSIS Greek | `https://raw.githubusercontent.com/openscriptures/strongs/master/greek/StrongsGreekDictionaryXML_1.4/strongsgreek.xml` | fetched 2026-11-14 | witness only |

Provenance: James Strong, *Strong's Exhaustive Concordance* (1890/1894,
public domain); G. Abbott-Smith, *A Manual Greek Lexicon of the New Testament*
(1922/1923, public domain); Brown–Driver–Briggs, *A Hebrew and English Lexicon
of the Old Testament* (1906, public domain); CrossWire packaging; OpenScriptures
transcription used only for differential validation.

All six resources were fetched into `cache/lexicon/` by `scripts/fetch.zig`.
The four zips are extracted into `cache/lexicon/<name>/`.

## Module-level facts

There is no `DataFormat` or `ContentType` key in these module configs. The
driver/feature keys are:

| Module | ModDrv | SourceType | Encoding | CompressType | Feature |
|---|---|---|---|---|---|
| StrongsGreek | `zLD` | TEI | UTF-8 | ZIP | GreekDef |
| StrongsHebrew | `RawLD` | absent | absent | absent | HebrewDef |
| AbbottSmith | `zLD` | TEI | UTF-8 | ZIP | GreekDef |
| BDBGlosses_Strongs | `zLD` | TEI | UTF-8 | ZIP | HebrewDef |

The zLD files are zlib-compressed blocks; the `ZIP` name refers to Sword's
compression layer, not a ZIP archive inside the module directory.

### zLD (`StrongsGreek`, `AbbottSmith`, `BDBGlosses_Strongs`)

Files for a zLD module are `dict.dat`, `dict.idx`, `dict.zdx`, `dict.zdt`.

* `dict.dat` is a sequence of variable-length key records:

  ```text
  key bytes | CR LF | u32 block_index | u32 entry_index | CR LF
  ```

  Keys are UTF-8 and do not include a length prefix. The terminating CRLF is
  literal. The first record of StrongsGreek is `00000`, a meta/introduction
  entry. AbbottSmith keys are Greek headwords; BDB keys are `Hdddd`.

* `dict.idx` is an array of 8-byte little-endian records:

  ```text
  u32 dat_record_offset | u32 key_record_length_without_final_CRLF
  ```

  It is sorted by the module's collation. For StrongsGreek and BDB the order is
  usable numerically; for AbbottSmith it is **not** the `.dat` order (the first
  index record points at dat offset 51026, not 0). A builder should parse
  `.dat` records directly and use `.idx` only if it needs module collation.

* `dict.zdx` is an array of 8-byte little-endian records:

  ```text
  u32 zdt_offset | u32 compressed_length
  ```

  Compressed blocks are separated by a literal 2-byte CRLF. For StrongsGreek
  the first record is `(0, 4730)` and the next begins at 4732.

* `dict.zdt` bytes at a zdx offset are a zlib stream (`78 9c` in the samples).
  The decompressed block begins:

  ```text
  u32 entry_count
  entry_count × (u32 entry_offset | u32 entry_length)
  entry bytes
  ```

  The first entry offset is `4 + entry_count * 8`. Entries are UTF-8 TEI-ish
  fragments and many end with a literal NUL byte. StrongsGreek zLD has 192
  blocks, AbbottSmith 197, BDB 290. Blocks hold 30 entries except the last
  (StrongsGreek 12, AbbottSmith 16, BDB 4).

Example StrongsGreek `.dat` beginning:

```text
30 30 30 30 30 0d 0a 00 00 00 00 00 00 00 00 0d 0a
"00000" CRLF  block=0  entry=0  CRLF
```

Example decompressed block header:

```text
1e 00 00 00  f4 00 00 00  20 0b 00 00  14 0c 00 00 ...
count=30      first_offset=244       first_length=2848 ...
```

The first entry starts at offset 244, immediately after the 30-entry table.

### RawLD (`StrongsHebrew`)

Files are `strongshebrew.dat`, `strongshebrew.idx`, and `strongs.doc`.

* `strongshebrew.idx` is an array of 6-byte little-endian records:

  ```text
  u32 dat_offset | u16 entry_length
  ```

  There are 8,675 records. Entry 0 is the unkeyed introduction; entries 1..8674
  are keyed `00001`..`08674`.

* `.dat` entry ranges start at the inline key line and exclude the
  inter-entry separator. The key line is `NNNNN\` followed by LF. Between
  records the file contains a separator of the form:

  ```text
  LF "$$T" 7 decimal digits LF "\"
  ```

  e.g. `\n$$T0000002\n\`. It is not part of either neighboring range.

* RawLD has no markup tags. There is one literal `<oniy` inside a transliteration
  (`tsiph<oniy`), which must not be mistaken for markup. There are 7 non-UTF-8
  bytes, all `0x8A`, embedded as `&` + `0x8A` in a few entries. The module has
  no `Encoding` key; the builder must have an explicit replacement/drop policy.

Example `.idx` beginning:

```text
00 00 00 00 d7 09   -> offset 0, length 2519
e3 09 00 00 cb 00   -> offset 2531, length 203
bb 0a 00 00 52 00   -> offset 2747, length 82
```

The gap between offset 2734 and 2747 is the separator, not lost text.

## Key coverage

| Module | Records | Keyed range | Missing | Notes |
|---|---:|---|---|---|
| StrongsGreek | 5,742 | `00000` intro; numeric bases 1..5624; 74 suffix keys `A/B/C` | **135** numbers in 1..5624 | all suffix entries are `@@@@` stubs; 178 additional >5624 entries are also stubs |
| StrongsHebrew | 8,675 | intro + `00001`..`08674` | 0 | contiguous |
| BDBGlosses_Strongs | 8,674 | `H0001`..`H8674` | 0 | contiguous; no empty entry |
| AbbottSmith | 5,896 | Greek headwords (not Strong's numbers) | n/a | **no Strong's key**; 488 `n="G..."` refs are cross-references, not IDs |
| OSIS Greek | 5,624 | `strongs` 00001..05624 | 0 | witness only |
| OSIS Hebrew | 8,674 | `div type="entry" n=1..8674` | 0 | witness only |

StrongsGreek exact facts:

* 5,742 records = 1 intro + 5,667 numeric base entries + 74 suffix stubs.
* Suffix distribution: 68 `A`, 5 `B`, 1 `C`; every suffix key has an
  unsuffixed sibling and every suffix entry is a `@@@@` stub.
* 178 entries above number 5624 are stubs, so the addressable primary range is
  1..5624, not 1..7003.
* Inside 1..5624, 5,489 numbers have content and 135 are gaps. Examples of the
  missing numbers: `103, 243, 295, 735, 1418, 1438, 1800, 2087, 2148, 2309,
  2717, 2736, 3179, 3203...`.
* The first gap-contiguous sequence is `3203..`; the full list belongs in the
  generated `differences.txt`, not in this static document.

StrongsHebrew exact facts:

* Entry 0 is a 2,519-byte introduction without a key.
* Entries 1..8674 are keyed and contiguous; no gaps.
* Entry text begins with the key line; build must strip `^[0-9]{5}\\\n` from the
  payload. The file contains CRLF and bare LF line endings; normalise both.

## Markup/tag counts (observed on the real bytes)

Counts are start-tag occurrences over every entry. Self-closing tags are also
counted as starts. Where an end count differs, the difference is explained by
self-closing tags (for example `<lb/>` and `<sense/>`).

### StrongsGreek

| tag | starts |
|---|---:|
| `orth` | 16,614 |
| `lb` | 12,638 (all self-closing) |
| `entryFree` | 5,742 |
| `def` | 5,741 |
| `pron` | 5,486 |

No other start tags occur. The only end tags are `orth`, `entryFree`, `def`,
and `pron`. Entries frequently end in NUL.

Representative entries:

```text
00001:
<entryFree n="1">
<orth>ἄλφα</orth><lb/>
<orth type="writing">a[lfa</orth> ...
<def>... first letter of the alphabet ...</def>
</entryFree>\0

00031:
<entryFree n="31"><orth>ἀγγελία</orth><lb/>...
```

`00031A` is a stub:

```text
<entryFree n="0031a">
<orth>ἀγγέλλω</orth><lb/>
<orth rend="bold" type="trans">ajggevllw</orth>
<def>@@@@0031a</def>
</entryFree>\0
```

### StrongsHebrew

No markup vocabulary. Entry 00001:

```text
00001\
 1  'ab  awb

 a primitive word; father ...:--chief, (fore-)father(-less), ...
```

There is one literal `<oniy` and 7 `0x8A` bytes; neither is a tag.

### AbbottSmith

Keys are Greek headwords, and entry attributes use the lowercase Greek form.
The `<foreign n="H...">` and `<foreign n="G...">` attributes occur inside prose
and are cross-references, not primary Strong's keys.

| tag | starts |
|---|---:|
| `ref` | 46,427 |
| `foreign` | 30,996 |
| `hi` | 23,564 |
| `sense` | 9,370 |
| `seg` | 6,484 |
| `form` | 5,904 |
| `entry` | 5,896 |
| `etym` | 4,546 |
| `re` | 401 |
| `gramGrp` | 367 |
| `pos` | 364 |
| `usg` | 14 |
| `lb` | 6 |
| `checked` | 3 |
| `subc` | 2 |

Self-closing: `lb` 6, `gramGrp` 3, `sense` 1, `foreign` 1. The correspondence
between starts/ends plus self-closing counts is otherwise exact.

Representative keys: `Α`, `ἈΑΡΏΝ`, `ἈΒΑΔΔΏΝ`, `ΚΕΝΌΩ`, `ὨΦΈΛΙΜΟΣ`.

### BDBGlosses_Strongs

| tag | starts |
|---|---:|
| `hi` | 13,443 |
| `foreign` | 11,327 |
| `title` | 9,289 |
| `entryFree` | 8,674 |
| `xr` | 5,724 |
| `ref` | 5,724 |
| `sense` | 4,617 |

Self-closing: `sense` 2. All entries are nonempty; some are cross-reference
entries of the form `<xr type="see"><ref target="self:H...">...</ref></xr>`.

Representative entries: `H0001`, `H0002`, `H4338`, `H4339`, `H8674`.

### Five-entry samples (truncated)

StrongsHebrew (key line retained here to show the on-disk shape):

```text
00001\ 1 'ab awb a primitive word; father ...
00002\ 2 'ab ab (Aramaic) corresponding to 1:--father.
04337\ 4337 Meysha` may-shah' from 3467; safety; Mesha ...
04338\ 4338 Meysha` may-shaw' a variation for 4337 ...
08674\ 8674 Tattnay tat-ten-ah'-ee of foreign derivation ...
```

StrongsGreek:

```text
00001   ἄλφα; "of Hebrew origin; the first letter of the alphabet..."
00002   Ἀαρών; "Aaron, the brother of Moses"
02883   Κορνήλιος; "Cornelius, a Roman"
02884   κόρος; "a cor, i.e. a specific measure"
05274B  ὑπόλειμμα ὑπόλιμμα; stub definition "@@@@5274b"
```

AbbottSmith (keys are headwords):

```text
Α         alpha, the first letter of the Greek alphabet
ἈΑΡΏΝ     Aaron; Heb. H175
ἈΒΑΔΔΏΝ   Abaddon, the angel of the Abyss; Heb. H11
ΚΕΝΌΩ     to empty, make empty/vain
ὨΦΈΛΙΜΟΣ  useful, serviceable, profitable
```

BDBGlosses_Strongs:

```text
H0001   אָב father; senses 1-9
H0002   אַב / אַבָּא father
H4338   מֵישַׁע self-reference cross-reference
H4339   מֵישָׁר evenness, uprightness, equity
H8674   תַּתְּנַי self-reference cross-reference
```

StrongsHebrew uses the key line `^[0-9]{5}\
`; the other three are zLD
entries and end with a NUL byte. The sample excerpts deliberately preserve
enough source markup/characters to show why the builder needs an explicit
flattening step.

## OSIS witnesses

Never ship these files. They are UTF-8 XML and are used only by
`build_lexicon.zig` to produce a difference report.

### OSIS Greek

* Root `strongsdictionary`, internal DTD, 5,624 `<entry>` elements.
* Every entry has `strongs="00001"` style padded number; all 1..5624 present,
  no duplicates.
* Entry structure:

  ```xml
  <entry strongs="00001">
    <strongs>1</strongs>
    <greek BETA="*A" unicode="Α" translit="A"/>
    <pronunciation strongs="al'-fah"/>
    <strongs_derivation>of Hebrew origin;</strongs_derivation>
    <strongs_def>...</strongs_def>
    <kjv_def>--Alpha.</kjv_def>
    <see language="GREEK" strongs="427"/>
  </entry>
  ```

* Start-tag counts: `see` 7,063, `strongsref` 7,061, `greek` 6,129,
  `pronunciation` 5,651, `entry`/`strongs` 5,624, `kjv_def` 5,520,
  `strongs_derivation` 5,510, `strongs_def` 5,504, `latin` 12.
* Quality: 101 entries lack `<greek>` and `<pronunciation>`; 114 lack
  `<strongs_derivation>`; 120 lack `<strongs_def>`; 104 lack `<kjv_def>`.

### OSIS Hebrew

* Namespace `http://www.bibletechnologies.net/2003/OSIS/namespace`, UTF-8 BOM.
* 8,674 `div type="entry" n="1".."8674"` elements under one
  `div type="glossary"`; all numbers present, no duplicates.
* Entry shape:

  ```xml
  <div type="entry" n="1">
    <w gloss="4a" lemma="אָב" morph="n-m" POS="awb" xlit="ʼâb"
       ID="H1" xml:lang="heb">אב</w>
    <foreign xml:lang="grc">
      <w gloss="G:1118"/> ...
    </foreign>
    <list><item>1) father of an individual</item>...</list>
    <note type="exegesis">...</note>
    <note type="explanation">...</note>
    <note type="translation">...</note>
  </div>
  ```

* Element counts: 8,674 entry divs, 31,905 `w`, 26,235 `note`, 24,841 `item`,
  14,548 `hi`, 8,674 `list`, 3,686 `foreign`, 216 `catchWord`.
* Every entry has a `w`, a `list`, at least one `item`, and a `note`.
  The first/lexical `w` carries `lemma`, `POS`, `xlit`, `ID`, and often `morph`.

## Differential witness and build design

Proposed `scripts/build_lexicon.zig` pipeline:

1. Parse the four Sword modules from their real files as described above.
2. Parse both OSIS witnesses. They are validation data only and never enter the
   blob.
3. Build primary Hebrew (StrongsHebrew), primary Greek (StrongsGreek), and
   scholarly Hebrew (BDB). Parse AbbottSmith only for its entry count; the
   scholarly Greek table is zero-filled by the Phase B ruling.
4. Normalise every selected entry to plain UTF-8 text: strip tags, decode
   entities, collapse whitespace, drop trailing NUL, replace the 7 raw `0x8A`
   bytes with U+FFFD, and reject empty output. Do not keep a source-specific
   markup dialect in the blob.
5. Write a deterministic blob and `cache/lexicon/differences.txt`.
6. Run the blob validator over the final image before writing it.

Differential checks (all emitted, never silently repaired):

| Check | Current expected |
|---|---|
| Greek primary vs OSIS: OSIS numbers missing from primary | 135 (empty primary slots) |
| Greek primary >5624 | 178 stubs; ignored and listed as out-of-witness |
| Greek suffix keys | 74 stubs; ignored and listed |
| Greek empty-vs-nonempty | no content entries empty; 135 gaps |
| Hebrew primary vs OSIS | 0 missing; 0 empty-vs-nonempty |
| BDB vs OSIS Hebrew | 0 missing; 0 empty-vs-nonempty |
| AbbottSmith mapping | 4,884/5,896 matched by accent-folded/all-primary-orth comparison; 1,012 unmatched; 87 ambiguous lemma groups |
| AbbottSmith matched against OSIS unicode | 5,042/5,896 (witness-only alternative; 854 unmatched) |

The differences file should be line-oriented and skippable, for example:

```text
greek-primary-missing 103
greek-primary-missing 243
...
greek-primary-stub 5656
...
abbott-unmapped ΑΒΕΙΛΗΝΉ
abbott-ambiguous ΑΓΙΟΣ 00039 00040
```

The build proceeds after writing the report. A difference is visible data, not a
silent fallback. The exact failure policy is an open question for approval.

Phase B ruling applied: the scholarly Greek table is emitted as 5,624 zero
spans. Abbott-Smith is parsed only for its entry count; no Strong's mapping is
invented and no witness text is substituted.

## Draft blob contract

The reviewable C declarations are in `src/lexicon.h`. The scholarly Greek table
is present but deliberately all-empty under the approved Phase B ruling; it is
reserved for a future curated Abbott-Smith mapping. The blob is a little-endian
image:

```text
usfx_lexicon_header (96 bytes)
primary Hebrew table      8674 × usfx_lexicon_span
primary Greek table       5624 × usfx_lexicon_span
scholarly Hebrew table    8674 × usfx_lexicon_span
scholarly Greek table     5624 × usfx_lexicon_span
UTF-8 plain-text string pool
optional trailing padding
```

Each span is `{ u32 offset_bytes, u32 length_bytes }`, relative to the string
pool. A gap is exactly `{0, 0}`. An entry at pool offset 0 is legal when its
length is nonzero. Entry text is plain UTF-8, not HTML/TEI; the popup can use
`textContent`.

Header fields:

```c
struct usfx_lexicon_header {
    uint8_t magic[8];                 // "USFXLEX1"
    uint32_t version;                 // 1
    uint32_t header_bytes;            // 96
    uint32_t blob_bytes;
    uint32_t string_pool_offset_bytes;
    uint32_t string_pool_length_bytes;
    uint32_t table_count;             // 4
    uint32_t reserved0;
    uint32_t primary_hebrew_base;     // 1
    uint32_t primary_hebrew_count;    // 8674
    uint32_t primary_hebrew_offset_bytes;
    uint32_t primary_greek_base;      // 1
    uint32_t primary_greek_count;     // 5624
    uint32_t primary_greek_offset_bytes;
    uint32_t scholarly_hebrew_base;   // 1
    uint32_t scholarly_hebrew_count;  // 8674
    uint32_t scholarly_hebrew_offset_bytes;
    uint32_t scholarly_greek_base;    // 1
    uint32_t scholarly_greek_count;   // 5624
    uint32_t scholarly_greek_offset_bytes;
    uint32_t reserved[3];             // zero
};
```

Validation requirements:

* magic/version/header size/table count/blob size are exact;
* every table offset is 4-aligned and its full byte range is inside the blob;
* every non-gap span lies wholly inside the string pool;
* every gap is `{0,0}`;
* `base + count` does not overflow;
* fixed v1 ranges are Hebrew 1..8674 and Greek 1..5624;
* no table overlaps the header, pool, or another table.

Lookup `usfx_lexicon_entry` parses an uppercase `H`/`G` code followed by decimal
digits, then indexes the appropriate table with `number - base`. Missing gaps
and out-of-range numbers return 0. On a hit it fills `primary` and `scholarly`
spans independently; either may be a gap when the source lacks that layer.

### Scholarly Greek mapping caveat

Abbott-Smith has **no Strong's keys**. The only sound path to a Strong's-indexed
scholarly layer is a build-time lemma join. The preliminary comparison gives
4,884 exact accent-folded matches against all primary Greek `<orth>` forms
(1,012 unmatched), or 5,042 against the OSIS Greek `unicode` witness (854
unmatched). Ambiguities (87 groups, e.g. `ἍΓΙΟΣ` matching G39/G40) must not be
silently resolved. This is an open decision: accept gaps, add a manual mapping,
or use a witness-assisted disambiguation rule. Until approved, unmatched
Phase B ruling: until that mapping is approved, the entire scholarly Greek table
is zero-filled; Abbott-Smith entries are not guessed into Strong's slots.

## WASM region and exports

Memory grows from **104 MiB to 112 MiB**:

```text
old arena = 102,882,304 bytes
new lexicon region = 8,388,608 bytes (8 MiB)
new arena = 111,270,912 bytes
new memory = 117,440,512 bytes (112 MiB)
remaining headroom = 6,169,600 bytes for stack/static
```

The Phase B build produced a 2,854,331-byte blob: 2,625,467 bytes of plain text,
228,768 bytes for four span tables, and 96 bytes of header. That leaves ample
headroom in the 8 MiB region. The builder fails if the actual blob exceeds the
region; it never silently truncates.

The region is a new `char lexicon[USFX_WASM_LEXICON_BYTES_MAX]` after the
existing `html` region. Existing region offsets stay unchanged; the arena sum and
`_Static_assert`s gain one term. `USFX_WASM_ARENA_BYTES` is 111,270,912 and
`USFX_WASM_MEMORY_BYTES` is 117,440,512.

Exports, following the `find_reference`/`nav_neighbor` static-state pattern:

```c
uint32_t usfx_wasm_lexicon_ptr(void);
uint32_t usfx_wasm_lexicon_capacity(void);
uint32_t usfx_wasm_lexicon_ready(uint32_t length_bytes); // 1 valid, 0 invalid
uint32_t usfx_wasm_lexicon_entry(uint32_t code_length_bytes); // 1 found, 0 miss
uint32_t usfx_wasm_lexicon_primary_ptr(void);
uint32_t usfx_wasm_lexicon_primary_length(void);
uint32_t usfx_wasm_lexicon_scholarly_ptr(void);
uint32_t usfx_wasm_lexicon_scholarly_length(void);
```

* JS copies the blob into `lexicon_ptr` and calls `lexicon_ready(length)`.
* `lexicon_entry` reads the H/G code from the existing shared 64-byte query
  scratch and validates it against the current blob.
* On a miss, the two pointer accessors return 0 and lengths return 0. On a hit,
  each layer is independent; a missing primary does not suppress scholarly
  text.
* `lexicon_ready` caches a validated view/statics only after full validation.
  The blob region itself is never modified.

## Open questions for approval

1. **Abbott-Smith mapping.** No Strong's keys exist in the module. Proposed:
   accent-folded Greek-lemma join to primary forms, list all unmatched and
   ambiguous cases, leave gaps. Accept 4,884/5,896 coverage, use the OSIS
   witness-assisted 5,042/5,896 alternative, or add a curated mapping?
2. **Greek primary gaps.** 135 numbers in 1..5624 are absent from the shipped
   CrossWire module. Proposed: keep gaps and the external-link fallback; do not
   substitute OSIS text, because the OSIS files are witness-only.
3. **Text representation.** Proposed plain UTF-8 with flattened markup and
   normalised line breaks. This loses italics/links but keeps the popup
   textContent-only and auditable.
4. **Raw Hebrew bytes.** 7 `0x8A` bytes need a policy. Proposed: replace with
   U+FFFD and record each occurrence in `differences.txt`.
5. **Differences policy.** Proposed: build still writes the blob and report,
   and does not fail solely because witness differences exist. Confirm whether
   any category should be fatal.
6. **Naming.** C API draft uses the existing `usfx_` prefix
   (`usfx_lexicon_blob_validate`, `usfx_lexicon_entry`); WASM names use
   `usfx_wasm_lexicon_*`. Confirm before header is frozen.
