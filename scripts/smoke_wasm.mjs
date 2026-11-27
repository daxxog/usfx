// smoke_wasm.mjs — Node smoke test for zig-out/usfx.wasm.
//
// It is not part of `zig build test` because Node is an external tool; run it
// after `zig build wasm`. It compiles the cached eng-web fixture inside the
// module, then exercises every M5 export: book list, search, hit rendering,
// neighbour navigation, and a chapter with verse-number anchors.
//
// Usage: node scripts/smoke_wasm.mjs [path-to-usfx.wasm] [path-to-fixture]

import fs from "node:fs";
import { performance } from "node:perf_hooks";

const wasmPath = process.argv[2] ?? "zig-out/usfx.wasm";
const fixturePath = process.argv[3] ?? "cache/web/eng-web_usfx.xml";

const wasmBytes = fs.readFileSync(wasmPath);
const fixture = fs.readFileSync(fixturePath);
const { instance } = await WebAssembly.instantiate(wasmBytes, {});
const api = instance.exports;
const u32 = (value) => value >>> 0;

// The module reserves exactly 280 MiB; a changed -initial-memory silently
// invalidates every pointer the page copies into.
const memoryBytes = api.memory.buffer.byteLength;
if (memoryBytes !== 293601280) {
  throw new Error(`linear memory is ${memoryBytes}, expected 293601280 bytes`);
}
if (u32(api.usfx_wasm_memory_bytes()) !== memoryBytes) {
  throw new Error("module memory_bytes export disagrees with linear memory");
}

const exports = WebAssembly.Module.exports(new WebAssembly.Module(wasmBytes));
console.log(`wasm exports (${exports.length}):`);
console.log(exports.map((entry) => `${entry.kind}:${entry.name}`).join(" "));

if (api.usfx_wasm_init() !== 1) throw new Error("ABI version mismatch");
const capacity = api.usfx_wasm_input_capacity();
if (fixture.length > capacity) {
  throw new Error(`fixture ${fixture.length} exceeds input capacity ${capacity}`);
}
new Uint8Array(api.memory.buffer, api.usfx_wasm_input_ptr(), fixture.length)
  .set(fixture);

const decoder = new TextDecoder("utf-8");
const readString = (pointer, length) =>
  decoder.decode(new Uint8Array(api.memory.buffer, pointer, length));
const statusText = (status) => readString(
  api.usfx_wasm_status_string_ptr(status),
  api.usfx_wasm_status_string_length(status));
const bookCode = (index) => readString(
  api.usfx_wasm_book_code_ptr(index), api.usfx_wasm_book_code_length(index));
function routeHash(text) {
  const bytes = new TextEncoder().encode(text);
  if (bytes.length > api.usfx_wasm_search_query_capacity()) {
    throw new Error(`route hash ${text} exceeds the shared scratch`);
  }
  new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(), bytes.length)
    .set(bytes);
  const kind = u32(api.usfx_wasm_route(bytes.length));
  return {
    kind,
    book: u32(api.usfx_wasm_route_book_index()),
    chapter: u32(api.usfx_wasm_route_chapter_index()),
    verse: u32(api.usfx_wasm_route_verse_number()),
    query: u32(api.usfx_wasm_route_query_length()) === 0 ? "" :
      readString(u32(api.usfx_wasm_route_query_ptr()),
                 u32(api.usfx_wasm_route_query_length())),
    queryLength: u32(api.usfx_wasm_route_query_length()),
    offset: u32(api.usfx_wasm_route_search_offset()),
  };
}
function lexiconLookup(code) {
  const bytes = new TextEncoder().encode(code);
  if (bytes.length > api.usfx_wasm_search_query_capacity()) {
    throw new Error(`code ${code} exceeds the shared scratch`);
  }
  new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(), bytes.length)
    .set(bytes);
  const found = u32(api.usfx_wasm_lexicon_entry(bytes.length));
  return {
    found,
    primary: found ? readString(u32(api.usfx_wasm_lexicon_primary_ptr()),
      u32(api.usfx_wasm_lexicon_primary_length())) : "",
    scholarly: found ? readString(u32(api.usfx_wasm_lexicon_scholarly_ptr()),
      u32(api.usfx_wasm_lexicon_scholarly_length())) : "",
  };
}
function resolveReference(text) {
  const bytes = new TextEncoder().encode(text);
  if (bytes.length > api.usfx_wasm_search_query_capacity()) {
    throw new Error(`reference ${text} exceeds the shared scratch`);
  }
  new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(), bytes.length)
    .set(bytes);
  return {
    found: u32(api.usfx_wasm_find_reference(bytes.length)),
    book: u32(api.usfx_wasm_ref_book_index()),
    chapter: u32(api.usfx_wasm_ref_chapter_index()),
    verse: u32(api.usfx_wasm_ref_verse_number()),
  };
}

const compileStart = performance.now();
const compileStatus = api.usfx_wasm_compile(fixture.length);
const compileMs = performance.now() - compileStart;
if (compileStatus !== 0) {
  throw new Error(`compile failed: ${compileStatus} ${statusText(compileStatus)}`);
}

const lexicon = fs.readFileSync("cache/lexicon/lexicon.bin");
const lexiconCapacity = u32(api.usfx_wasm_lexicon_capacity());
if (lexicon.length > lexiconCapacity) {
  throw new Error(`lexicon ${lexicon.length} exceeds wasm capacity ${lexiconCapacity}`);
}
new Uint8Array(api.memory.buffer, api.usfx_wasm_lexicon_ptr(), lexicon.length)
  .set(lexicon);
if (u32(api.usfx_wasm_lexicon_ready(lexicon.length)) !== 1) {
  throw new Error("lexicon_ready rejected the built blob");
}
const h226 = lexiconLookup("H226");
if (h226.found !== 1 || h226.primary.length === 0 || h226.scholarly.length === 0) {
  throw new Error("H226 did not resolve primary + BDB text");
}
const g26 = lexiconLookup("G26");
if (g26.found !== 1 || g26.primary.length === 0 || g26.scholarly.length !== 0) {
  throw new Error("G26 did not resolve primary with empty scholarly text");
}

const bookCount = api.usfx_wasm_book_count();
function findBook(code) {
  for (let index = 0; index < bookCount; index += 1) {
    if (bookCode(index) === code) return index;
  }
  throw new Error(`${code} not found`);
}
const genIndex = findBook("GEN");
const matIndex = findBook("MAT");
const jhnIndex = findBook("JHN");
const revIndex = findBook("REV");
const genChapters = api.usfx_wasm_chapter_count(genIndex);

const listStart = performance.now();
const listStatus = api.usfx_wasm_render_book_list(genIndex, 0);
const listMs = performance.now() - listStart;
if (listStatus !== 0) {
  throw new Error(`book list failed: ${listStatus} ${statusText(listStatus)}`);
}
const bookList = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
// Exactly one chapter is current: the OPEN book's selected chapter entry.
// A second marker means the sidebar's aria-current state drifted.
const currentMarkers = [...bookList.matchAll(/class="current"/g)];
if (currentMarkers.length !== 1) {
  throw new Error(`book list has ${currentMarkers.length} current markers`);
}
const bookCodes = [...bookList.matchAll(
  /<span class="book-code">([^<]+)<\/span>/g,
)].map((match) => match[1]);
if (bookCodes[0] !== "FRT" || bookCodes[1] !== "GEN" || bookCodes[2] !== "EXO") {
  throw new Error(`unexpected first books: ${bookCodes.slice(0, 5).join(", ")}`);
}
if (!bookList.includes('<span class="book-name">Genesis</span>')) {
  throw new Error("display name missing from book list");
}
if (bookList.includes("book disabled")) {
  throw new Error("book list still contains disabled entries");
}
const bookHrefs = [...bookList.matchAll(
  /<a class="book[^"]*" href="([^"]+)"/g,
)].map((match) => match[1]);
if (bookHrefs[0] !== "#FRT.0") {
  throw new Error(`unexpected first plain anchor: ${bookHrefs.slice(0, 3).join(", ")}`);
}
// Multi-chapter books are disclosures now: the selected GEN opens, its first
// chapter is current, and every chapter entry contributes one numbered anchor.
if (!bookList.includes('<details class="book" open')
    || !bookList.includes('<summary class="selected" aria-current="page">')
    || !bookList.includes('href="#GEN.2"')
    || !bookList.includes('href="#GEN.1" class="current">1</a>')) {
  throw new Error("GEN accordion chrome is missing");
}
const genAnchors = [...bookList.matchAll(/<a href="#GEN\.\d+"/g)];
const psaAnchors = [...bookList.matchAll(/<a href="#PSA\.\d+"/g)];
if (genAnchors.length !== 50 || psaAnchors.length !== 150) {
  throw new Error(`chapter anchor counts: GEN ${genAnchors.length}, PSA ${psaAnchors.length}`);
}
// The single-chapter FRT stays a plain book anchor with no disclosure wrapper.
const frtItem = bookList.match(/<li><a class="book" href="#FRT\.0"[\s\S]*?<\/li>/);
if (!frtItem || frtItem[0].includes("<summary")) {
  throw new Error("FRT should be a plain book anchor, not an accordion");
}

const jhnCode = new TextEncoder().encode("JHN");
if (jhnCode.length > api.usfx_wasm_search_query_capacity()) {
  throw new Error("code exceeds the shared query scratch");
}
new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(), jhnCode.length)
  .set(jhnCode);
const jhnByCode = u32(api.usfx_wasm_book_index_of_code(jhnCode.length));
if (jhnByCode !== jhnIndex) {
  throw new Error(`JHN lookup returned ${jhnByCode}, expected ${jhnIndex}`);
}
const missingCode = new TextEncoder().encode("NOPE");
new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(), missingCode.length)
  .set(missingCode);
if (u32(api.usfx_wasm_book_index_of_code(missingCode.length)) !== 0xFFFFFFFF) {
  throw new Error("missing book code did not return the bad-index sentinel");
}
if (u32(api.usfx_wasm_render_chapter(jhnIndex, 0)) !== 0) {
  throw new Error("JHN 1 did not render");
}
if (u32(api.usfx_wasm_render_chapter(0, 0)) !== 0) {
  throw new Error("synthesized FRT chapter did not render");
}
const frtHtml = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (!frtHtml.includes('id="C-FRT-0"') || frtHtml.includes("chapter-label")) {
  throw new Error("FRT synthesized chapter shape is wrong");
}

const genNavStatus = u32(api.usfx_wasm_render_chapter_nav(genIndex, 0));
if (genNavStatus !== 0) throw new Error("GEN nav did not render");
const genNav = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
// eng-web has FRT before GEN, so GEN 1's previous target is the synthesized
// FRT chapter, not disabled; its next target is GEN 2, not EXO.
if (!genNav.includes('href="#FRT.0"') || !genNav.includes('href="#GEN.2"')) {
  throw new Error(`unexpected GEN nav: ${genNav}`);
}
if (genNav.includes("data-nav")) throw new Error("chapter nav still carries data-nav");
if (u32(api.usfx_wasm_render_chapter_nav(0, 0)) !== 0) {
  throw new Error("FRT nav did not render");
}
const frtNav = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (!frtNav.includes("chapter-nav-prev disabled")
    || !frtNav.includes('href="#GEN.1"')) {
  throw new Error(`unexpected FRT nav: ${frtNav}`);
}
if (u32(api.usfx_wasm_render_chapter_nav(genIndex, genChapters - 1)) !== 0) {
  throw new Error("GEN last nav did not render");
}
const genLastNav = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (!genLastNav.includes('href="#EXO.1"')) {
  throw new Error(`GEN last chapter does not lead to EXO 1: ${genLastNav}`);
}
const dagIndex = findBook("DAG");
const dagChapters = api.usfx_wasm_chapter_count(dagIndex);
const dagLastNumber = api.usfx_wasm_chapter_number(dagIndex, dagChapters - 1);
if (u32(api.usfx_wasm_render_chapter_nav(matIndex, 0)) !== 0) {
  throw new Error("MAT nav did not render");
}
const matNav = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (!matNav.includes(`href="#DAG.${dagLastNumber}"`)) {
  throw new Error(`MAT prev is not DAG ${dagLastNumber}: ${matNav}`);
}

const jhnReference = resolveReference("JHN.3.16");
if (jhnReference.found !== 1 || jhnReference.book !== jhnIndex
    || jhnReference.chapter >= api.usfx_wasm_chapter_count(jhnIndex)
    || api.usfx_wasm_chapter_number(jhnIndex, jhnReference.chapter) !== 3
    || jhnReference.verse !== 16) {
  throw new Error(`JHN.3.16 resolved incorrectly: ${JSON.stringify(jhnReference)}`);
}
if (u32(api.usfx_wasm_render_chapter(jhnReference.book, jhnReference.chapter)) !== 0) {
  throw new Error("JHN 3 did not render from a reference");
}
const jhnRefHtml = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (!jhnRefHtml.includes('data-verse-number="16"')) {
  throw new Error("JHN 3 fragment lacks the referenced verse anchor");
}

const revReference = resolveReference("REV.21.14");
if (revReference.found !== 1 || revReference.book !== revIndex
    || api.usfx_wasm_chapter_number(revReference.book, revReference.chapter) !== 21
    || revReference.verse !== 14) {
  throw new Error(`REV.21.14 resolved incorrectly: ${JSON.stringify(revReference)}`);
}
if (u32(api.usfx_wasm_render_chapter(revReference.book, revReference.chapter)) !== 0) {
  throw new Error("REV 21 did not render from a reference");
}
const revRefHtml = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (!revRefHtml.includes('data-verse-number="14"')) {
  throw new Error("REV 21 fragment lacks the referenced verse anchor");
}

const badReference = resolveReference("ZZZ.1.1");
if (badReference.found !== 0 || badReference.book !== 0xFFFFFFFF
    || badReference.chapter !== 0xFFFFFFFF || badReference.verse !== 0) {
  throw new Error(`bad reference state is wrong: ${JSON.stringify(badReference)}`);
}

const strongRoute = routeHash("H2222");
if (strongRoute.kind !== 3 || strongRoute.query !== "H2222") {
  throw new Error(`H2222 route failed: ${JSON.stringify(strongRoute)}`);
}
const referenceRoute = routeHash("ROM.14.24");
const romIndex = findBook("ROM");
if (referenceRoute.kind !== 2 || referenceRoute.book !== romIndex
    || api.usfx_wasm_chapter_number(referenceRoute.book, referenceRoute.chapter) !== 14
    || referenceRoute.verse !== 24) {
  throw new Error(`ROM.14.24 route failed: ${JSON.stringify(referenceRoute)}`);
}
const fallbackRoute = routeHash("zzz");
if (fallbackRoute.kind !== 3 || fallbackRoute.query !== "zzz") {
  throw new Error(`zzz route failed: ${JSON.stringify(fallbackRoute)}`);
}
const gloIndex = findBook("GLO");
const gloRoute = routeHash("GLO.0");
if (gloRoute.kind !== 2 || gloRoute.book !== gloIndex || gloRoute.chapter !== 0) {
  throw new Error(`GLO.0 route failed: ${JSON.stringify(gloRoute)}`);
}
const phraseRoute = routeHash("kingdom%20of");
if (phraseRoute.kind !== 3 || phraseRoute.query !== "kingdom of"
    || phraseRoute.offset !== 0) {
  throw new Error(`percent route failed: ${JSON.stringify(phraseRoute)}`);
}
if (u32(api.usfx_wasm_search(phraseRoute.queryLength)) !== 0) {
  throw new Error("decoded phrase search failed");
}
const phraseHits = u32(api.usfx_wasm_search_hit_count());
if (phraseHits < 1) throw new Error("decoded phrase had no matches");

// Route -> search -> render is the module's flow assumption: route strips the
// page suffix, search leaves the clean query in scratch, render reads it back.
const pagedRoute = routeHash("kingdom of@10");
if (pagedRoute.kind !== 3 || pagedRoute.query !== "kingdom of"
    || pagedRoute.queryLength !== 10 || pagedRoute.offset !== 10) {
  throw new Error(`offset route failed: ${JSON.stringify(pagedRoute)}`);
}
if (u32(api.usfx_wasm_search(pagedRoute.queryLength)) !== 0) {
  throw new Error("paged phrase search failed");
}
if (u32(api.usfx_wasm_render_search_hits()) !== 0) {
  throw new Error("paged hit render failed");
}
const pagedHtml = readString(api.usfx_wasm_html_ptr(),
  api.usfx_wasm_html_length());
if (!pagedHtml.includes('<a class="hits-prev" href="#kingdom of@0">')
    || !pagedHtml.includes('<a class="hits-next" href="#kingdom of@20">')) {
  throw new Error(`paged controls are wrong: ${pagedHtml.slice(0, 400)}`);
}
if (!pagedHtml.includes('<p class="hits-range">Showing 11–20 of ')) {
  throw new Error("paged range line is missing");
}

const query = new TextEncoder().encode("kingdom");
if (query.length > api.usfx_wasm_search_query_capacity()) {
  throw new Error("query exceeds the wasm search input");
}
new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(), query.length)
  .set(query);
const searchStart = performance.now();
const searchStatus = api.usfx_wasm_search(query.length);
const searchMs = performance.now() - searchStart;
if (searchStatus !== 0) {
  throw new Error(`search failed: ${searchStatus} ${statusText(searchStatus)}`);
}
const hitCount = api.usfx_wasm_search_hit_count();
const truncated = api.usfx_wasm_search_truncated();
const renderSearchStart = performance.now();
const renderSearchStatus = api.usfx_wasm_render_search_hits();
const renderSearchMs = performance.now() - renderSearchStart;
if (renderSearchStatus !== 0) {
  throw new Error(`hit render failed: ${renderSearchStatus} ${statusText(renderSearchStatus)}`);
}
const hitsHtml = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (!hitsHtml.includes("<mark>kingdom</mark>")) {
  throw new Error("search hit fragment has no <mark>");
}
const references = [...hitsHtml.matchAll(
  /<span class="search-reference">([^<]+)<\/span>/g,
)].map((match) => match[1]);
if (hitCount === 0 || hitCount > 1024) {
  throw new Error(`unexpected kingdom hit count ${hitCount}`);
}
// The native contract measurement finds 554 scripture-only matches; the wasm
// hit region holds up to 1024, so this common word must NOT be truncated. A
// genuinely super-common word (e.g. "and") still truncates by design.
if (hitCount < 1024 && truncated !== 0) {
  throw new Error("kingdom search must not report truncation below the cap");
}

const strongQuery = new TextEncoder().encode("H2222");
new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(), strongQuery.length)
  .set(strongQuery);
if (u32(api.usfx_wasm_search(strongQuery.length)) !== 0) {
  throw new Error("H2222 search failed");
}
const strongCount = u32(api.usfx_wasm_search_hit_count());
const strongRender = u32(api.usfx_wasm_render_search_hits());
if (strongRender !== 0 || strongCount !== 1) {
  throw new Error(`H2222 expected 1 hit, got ${strongCount}`);
}
const strongHtml = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (!strongHtml.includes("PSA 72:6")
    || !strongHtml.includes("href=\"#PSA.72.6\"")
    || !strongHtml.includes("<mark>water</mark>")) {
  throw new Error("H2222 hit is not the linked tagged water in PSA 72:6");
}
if (strongHtml.includes("data-book-index")) {
  throw new Error("search hits still carry data-book-index");
}
if (!strongHtml.includes('<div class="lexicon-card">')
    || !strongHtml.includes('<div class="lexicon-code">H2222</div>')
    || !strongHtml.includes('<div class="lexicon-primary">')
    || !strongHtml.includes('<p class="hits-range">Showing 1–1 of 1.</p>')) {
  throw new Error(`H2222 result lacks its lexicon card or range: ${strongHtml.slice(0, 400)}`);
}
// H1087's flattened definition reads "from 1086 ... see HEBREW for 01086".
// Its card is the real-blob proof that anchored digits linkify in C; the card
// renders even when this translation has no tagged verse for the code.
const refQuery = new TextEncoder().encode("H1087");
new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(), refQuery.length)
  .set(refQuery);
if (u32(api.usfx_wasm_search(refQuery.length)) !== 0
    || u32(api.usfx_wasm_render_search_hits()) !== 0) {
  throw new Error("H1087 search or render failed");
}
const refHtml = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (!refHtml.includes('href="#H1086">1086</a>')
    || !refHtml.includes('href="#H01086">01086</a>')) {
  throw new Error(`H1087 card lacks anchored links: ${refHtml.slice(0, 500)}`);
}

// The word popup is rendered entirely in C from [code][word][lemma] staged in
// one global scratch. H1087's definition is the real-blob proof that the C
// renderer linkifies its "from 1086" cue; an oversized sum must be rejected.
const popupCapacity = u32(api.usfx_wasm_popup_scratch_capacity());
if (popupCapacity !== 256) {
  throw new Error(`popup scratch capacity is ${popupCapacity}, expected 256`);
}
const popupParts = ["H1087", "water", "lemma"].map((part) =>
  new TextEncoder().encode(part));
const popupScratch = new Uint8Array(api.memory.buffer,
  u32(api.usfx_wasm_popup_scratch_ptr()), popupCapacity);
let popupOffset = 0;
for (const part of popupParts) {
  popupScratch.set(part, popupOffset);
  popupOffset += part.length;
}
const popupStatus = u32(api.usfx_wasm_render_lexicon_popup(
  popupParts[0].length, popupParts[1].length, popupParts[2].length));
if (popupStatus !== 0) {
  throw new Error(`H1087 popup failed: ${popupStatus} ${statusText(popupStatus)}`);
}
const popupHtml = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
for (const marker of ['strongs-word', 'strongs-code', 'strongs-lemma',
                      'strongs-primary', 'href="#H1086"', 'strongs-external']) {
  if (!popupHtml.includes(marker)) {
    throw new Error(`H1087 popup lacks ${marker}: ${popupHtml.slice(0, 500)}`);
  }
}
const oversizedStatus = u32(api.usfx_wasm_render_lexicon_popup(
  popupParts[0].length, popupCapacity, 1));
if (oversizedStatus !== 0xFFFFFFFF || u32(api.usfx_wasm_html_length()) !== 0) {
  throw new Error("oversized popup did not return BAD_INDEX with empty HTML");
}

// eng-web tags begin at G1000; G26 has no tagged verse in this fixture. G5368
// is the tagged love-word code, so it is the broader Greek sanity check.
const greekQuery = new TextEncoder().encode("G5368");
new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(), greekQuery.length)
  .set(greekQuery);
if (u32(api.usfx_wasm_search(greekQuery.length)) !== 0) {
  throw new Error("G5368 search failed");
}
const greekCount = u32(api.usfx_wasm_search_hit_count());
if (greekCount < 1) throw new Error("G5368 returned no Greek matches");

const navStatus = api.usfx_wasm_nav_neighbor(genIndex, genChapters - 1, 1);
if (navStatus !== 1) throw new Error(`GEN last chapter has no next: ${navStatus}`);
const nextBook = api.usfx_wasm_nav_book_index();
const nextChapter = api.usfx_wasm_nav_chapter_index();
if (bookCode(nextBook) !== "EXO" || api.usfx_wasm_chapter_number(nextBook, nextChapter) !== 1) {
  throw new Error(`expected EXO 1 after GEN, got ${bookCode(nextBook)} ${
    api.usfx_wasm_chapter_number(nextBook, nextChapter)}`);
}
// The eng-web fixture includes the deuterocanon, so the book immediately
// before MAT is DAG, not MAL. Encounter order is the contract.
const seamSource = findBook("DAG");
const seamSourceChapters = api.usfx_wasm_chapter_count(seamSource);
if (api.usfx_wasm_nav_neighbor(seamSource, seamSourceChapters - 1, 1) !== 1) {
  throw new Error("DAG last chapter has no next");
}
const seamBook = api.usfx_wasm_nav_book_index();
const seamChapter = api.usfx_wasm_nav_chapter_index();
if (bookCode(seamBook) !== "MAT" || api.usfx_wasm_chapter_number(seamBook, seamChapter) !== 1) {
  throw new Error(`expected MAT 1 after DAG, got ${bookCode(seamBook)} ${
    api.usfx_wasm_chapter_number(seamBook, seamChapter)}`);
}

const renderStart = performance.now();
const renderStatus = api.usfx_wasm_render_chapter(matIndex, 0);
const renderMs = performance.now() - renderStart;
if (renderStatus !== 0) {
  throw new Error(`render failed: ${renderStatus} ${statusText(renderStatus)}`);
}
const html = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (!html.startsWith('<section class="chapter"')) {
  throw new Error("unexpected HTML fragment prefix");
}
if (!html.includes('data-verse-number="1"')) {
  throw new Error("verse-number anchors missing from MAT 1");
}
if (!html.includes('data-s="')) {
  throw new Error("Strong's data missing from a rendered chapter");
}

// ---------------------------------------------------------------------------
// Two-slot panes: slot 0 keeps the full Bible while slot 1 holds the default
// Greek NT (1904 Patriarchal / grcbyz, public domain).
// ---------------------------------------------------------------------------
const englishLanguage = readString(api.usfx_wasm_language_code_ptr(),
  api.usfx_wasm_language_code_length());
if (englishLanguage !== "eng") {
  throw new Error(`slot 0 language code is ${englishLanguage}, expected eng`);
}
if (u32(api.usfx_wasm_select_slot(1)) !== 1) {
  throw new Error("select_slot(1) did not select slot 1");
}
const greekFixture = fs.readFileSync("cache/grcbyz/grcbyz_usfx.xml");
const greekCapacity = api.usfx_wasm_input_capacity();
if (greekFixture.length > greekCapacity) {
  throw new Error(`Greek fixture ${greekFixture.length} exceeds slot 1 capacity ${greekCapacity}`);
}
new Uint8Array(api.memory.buffer, api.usfx_wasm_input_ptr(), greekFixture.length)
  .set(greekFixture);
const greekCompile = u32(api.usfx_wasm_compile(greekFixture.length));
if (greekCompile !== 0) {
  throw new Error(`slot 1 compile failed: ${greekCompile} ${statusText(greekCompile)}`);
}
const greekLanguage = readString(api.usfx_wasm_language_code_ptr(),
  api.usfx_wasm_language_code_length());
if (greekLanguage !== "grc") {
  throw new Error(`slot 1 language code is ${greekLanguage}, expected grc`);
}
const greekBookCount = u32(api.usfx_wasm_book_count());
if (greekBookCount < 27 || greekBookCount > 64) {
  throw new Error(`unexpected slot 1 book count ${greekBookCount}`);
}
const greekMat = resolveReference("MAT.1");
if (greekMat.found !== 1) {
  throw new Error(`MAT.1 absent from slot 1: ${JSON.stringify(greekMat)}`);
}
if (u32(api.usfx_wasm_render_chapter(greekMat.book, greekMat.chapter)) !== 0) {
  throw new Error("slot 1 MAT 1 did not render");
}
const greekMatHtml = readString(api.usfx_wasm_html_ptr(),
  api.usfx_wasm_html_length());
if (greekMatHtml.length === 0 || !greekMatHtml.includes('data-s="')
    || !greekMatHtml.includes('<section class="chapter"')) {
  throw new Error("slot 1 MAT 1 fragment is missing or has no Strong's tags");
}
// The cross-pane link contract needs tagged words in BOTH fragments; the
// primary slot's MAT 1 was rendered earlier and still sits in its own region.
const englishMat = (() => {
  u32(api.usfx_wasm_select_slot(0));
  const status = u32(api.usfx_wasm_render_chapter(findBook("MAT"), 0));
  if (status !== 0) throw new Error(`slot 0 MAT 1 re-render failed: ${status}`);
  const fragment = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
  u32(api.usfx_wasm_select_slot(1));
  return fragment;
})();
if (!englishMat.includes('data-s="')) {
  throw new Error("slot 0 MAT 1 fragment lacks Strong's tags for cross-pane links");
}

const greekStrongQuery = new TextEncoder().encode("G26");
new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(),
  greekStrongQuery.length).set(greekStrongQuery);
if (u32(api.usfx_wasm_search(greekStrongQuery.length)) !== 0) {
  throw new Error("slot 1 G26 search failed");
}
const greekStrongHits = u32(api.usfx_wasm_search_hit_count());
if (greekStrongHits < 1) {
  throw new Error("slot 1 G26 (agapao) returned no hits");
}
if (u32(api.usfx_wasm_select_slot(99)) !== 0xFFFFFFFF) {
  throw new Error("bad select_slot did not return BAD_INDEX");
}
if (u32(api.usfx_wasm_book_count()) !== greekBookCount) {
  throw new Error("bad select_slot changed the selected slot");
}
if (u32(api.usfx_wasm_render_chapter(greekMat.book, greekMat.chapter)) !== 0) {
  throw new Error("selected slot unusable after a bad select_slot");
}

if (u32(api.usfx_wasm_select_slot(0)) !== 0) {
  throw new Error("could not select slot 0 again");
}
const englishAgain = readString(api.usfx_wasm_language_code_ptr(),
  api.usfx_wasm_language_code_length());
if (englishAgain !== "eng") {
  throw new Error(`slot 0 language changed to ${englishAgain}`);
}
const hebrewAgain = new TextEncoder().encode("H2222");
new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(),
  hebrewAgain.length).set(hebrewAgain);
if (u32(api.usfx_wasm_search(hebrewAgain.length)) !== 0
    || u32(api.usfx_wasm_search_hit_count()) !== 1) {
  throw new Error("slot 0 lost its H2222 search state");
}
if (u32(api.usfx_wasm_render_search_hits()) !== 0) {
  throw new Error("slot 0 hit render failed after returning from slot 1");
}
const englishCardHtml = readString(api.usfx_wasm_html_ptr(),
  api.usfx_wasm_html_length());
if (!englishCardHtml.includes("lexicon-card")
    || !englishCardHtml.includes("PSA 72:6")) {
  throw new Error("slot 0 lexicon card was clobbered by slot 1");
}
if (u32(api.usfx_wasm_render_chapter(matIndex, 0)) !== 0
    || !readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length()).includes('data-s="')) {
  throw new Error("slot 0 MAT 1 lost its Strong's tags");
}

// ---------------------------------------------------------------------------
// Third slot: eng-kjv2006 (KJV with Strong's numbers). The slot 0/1 state
// asserted above stays untouched; slot 2 is selected only for this block.
// ---------------------------------------------------------------------------
const packedCode = (code) => {
  const bytes = new TextEncoder().encode(code);
  if (bytes.length !== 3) throw new Error(`bad three-letter code ${code}`);
  return bytes[0] | (bytes[1] << 8) | (bytes[2] << 16);
};
if (u32(api.usfx_wasm_code_testament(packedCode("MAT"))) !== 1
    || u32(api.usfx_wasm_code_testament(packedCode("GEN"))) !== 0
    || u32(api.usfx_wasm_code_testament(packedCode("TOB"))) !== 2) {
  throw new Error("code_testament spot checks failed");
}
if (u32(api.usfx_wasm_select_slot(2)) !== 2) {
  throw new Error("select_slot(2) did not select slot 2");
}
const kjvFixture = fs.readFileSync("cache/kjv/eng-kjv2006_usfx.xml");
const kjvCapacity = api.usfx_wasm_input_capacity();
if (kjvFixture.length > kjvCapacity) {
  throw new Error(`KJV ${kjvFixture.length} exceeds slot 2 capacity ${kjvCapacity}`);
}
new Uint8Array(api.memory.buffer, api.usfx_wasm_input_ptr(), kjvFixture.length)
  .set(kjvFixture);
const kjvStart = performance.now();
const kjvCompile = u32(api.usfx_wasm_compile(kjvFixture.length));
const kjvCompileMs = performance.now() - kjvStart;
if (kjvCompile !== 0) {
  throw new Error(`slot 2 compile failed: ${kjvCompile} ${statusText(kjvCompile)}`);
}
const kjvBookCount = u32(api.usfx_wasm_book_count());
if (kjvBookCount !== 66) {
  throw new Error(`KJV should have 66 books, got ${kjvBookCount}`);
}
const kjvRoute = routeHash("MAT.24.6");
if (kjvRoute.kind !== 2 || kjvRoute.verse !== 6) {
  throw new Error(`slot 2 MAT.24.6 route failed: ${JSON.stringify(kjvRoute)}`);
}
if (u32(api.usfx_wasm_render_chapter(kjvRoute.book, kjvRoute.chapter)) !== 0) {
  throw new Error("slot 2 MAT 24 did not render");
}
const kjvMatHtml = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
// Tag markup splits the phrase across two <w> spans, so compare plain text.
const plainText = (fragment) =>
  fragment.replace(/<[^>]+>/g, " ").replace(/\s+/g, " ").trim();
if (!plainText(kjvMatHtml).includes("rumours of wars")) {
  throw new Error("slot 2 MAT 24:6 lacks the KJV 'rumours of wars' wording");
}

// data-v belongs to the enclosing verse, even for words nested in character
// styles: the KJV's red-letter wj and divine-name nd spans must inherit it.
if (u32(api.usfx_wasm_render_chapter(kjvRoute.book, 4)) !== 0) {
  throw new Error("slot 2 MAT 5 did not render");
}
const kjvMat5Html = readString(api.usfx_wasm_html_ptr(),
  api.usfx_wasm_html_length());
if (!/<span class="wj">\s*<span class="w" data-v="3"[^>]*>Blessed<\/span>/
  .test(kjvMat5Html)) {
  throw new Error("KJV MAT 5 red-letter word lacks its verse's data-v=3");
}
const kjvGen = findBook("GEN");
if (u32(api.usfx_wasm_render_chapter(kjvGen, 1)) !== 0) {
  throw new Error("slot 2 GEN 2 did not render");
}
const kjvGenHtml = readString(api.usfx_wasm_html_ptr(),
  api.usfx_wasm_html_length());
if (!kjvGenHtml.includes(
  '<span class="nd"><span class="w" data-v="4" data-s="H3068">LORD</span></span>')) {
  throw new Error("KJV GEN 2:4 nd LORD lacks data-v=4");
}
const kjvPsa = findBook("PSA");
if (u32(api.usfx_wasm_render_chapter(kjvPsa, 2)) !== 0) {
  throw new Error("slot 2 PSA 3 did not render");
}
const kjvPsaHtml = readString(api.usfx_wasm_html_ptr(),
  api.usfx_wasm_html_length());
if (!kjvPsaHtml.includes(
  '<span class="nd"><span class="w" data-v="1" data-s="H3068">LORD</span></span>')) {
  throw new Error("KJV PSA 3:1 nd LORD lacks data-v=1");
}
if (!/<div class="d">[\s\S]{0,80}?<span class="w" data-v="0"/.test(kjvPsaHtml)) {
  throw new Error("KJV PSA 3 d-title words lack data-v=0");
}

const kjvStrong = new TextEncoder().encode("G189");
new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(), kjvStrong.length)
  .set(kjvStrong);
if (u32(api.usfx_wasm_search(kjvStrong.length)) !== 0
    || u32(api.usfx_wasm_render_search_hits()) !== 0) {
  throw new Error("slot 2 G189 search or render failed");
}
const kjvStrongHits = u32(api.usfx_wasm_search_hit_count());
const kjvHitsHtml = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (kjvStrongHits < 1 || !kjvHitsHtml.includes("MAT 24:6")) {
  throw new Error(`slot 2 G189 has ${kjvStrongHits} hits, none at MAT 24:6`);
}
if (u32(api.usfx_wasm_select_slot(0)) !== 0) {
  throw new Error("could not return to slot 0 after the KJV block");
}

// ---------------------------------------------------------------------------
// Fourth slot: the tagged Hebrew MT. Slot 0/1/2 assertions above stay intact.
// ---------------------------------------------------------------------------
if (u32(api.usfx_wasm_select_slot(3)) !== 3) {
  throw new Error("select_slot(3) did not select slot 3");
}
const hebrewFixture = fs.readFileSync("cache/hebrew/hboMT_usfx.xml");
const hebrewCapacity = api.usfx_wasm_input_capacity();
if (hebrewFixture.length > hebrewCapacity) {
  throw new Error(`Hebrew fixture ${hebrewFixture.length} exceeds slot 3 capacity ${
    hebrewCapacity}`);
}
new Uint8Array(api.memory.buffer, api.usfx_wasm_input_ptr(), hebrewFixture.length)
  .set(hebrewFixture);
const hebrewStart = performance.now();
const hebrewCompile = u32(api.usfx_wasm_compile(hebrewFixture.length));
const hebrewCompileMs = performance.now() - hebrewStart;
if (hebrewCompile !== 0) {
  throw new Error(`slot 3 compile failed: ${hebrewCompile} ${statusText(hebrewCompile)}`);
}
const hebrewLanguage = readString(api.usfx_wasm_language_code_ptr(),
  api.usfx_wasm_language_code_length());
if (hebrewLanguage !== "hbo") {
  throw new Error(`slot 3 language code is ${hebrewLanguage}, expected hbo`);
}
const hebrewBookCount = u32(api.usfx_wasm_book_count());
if (hebrewBookCount !== 39) {
  throw new Error(`Hebrew OT should have 39 books, got ${hebrewBookCount}`);
}
const hebrewGen = routeHash("GEN.1");
if (hebrewGen.kind !== 2
    || u32(api.usfx_wasm_render_chapter(hebrewGen.book, hebrewGen.chapter)) !== 0) {
  throw new Error("slot 3 GEN 1 did not render");
}
const hebrewGenHtml = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
// Exact TAHOT byte order: niqqud and cantillation are preserved verbatim.
const hebrewFirstWord = "\u05D1\u05BC\u05B0\u05E8\u05B5\u05D0\u05E9\u05C1\u05B4\u0596\u05D9\u05EA";
if (!hebrewGenHtml.includes('data-s="H0430"')
    || !hebrewGenHtml.includes(hebrewFirstWord)) {
  throw new Error("slot 3 GEN 1 lacks the tagged Hebrew first word");
}
const hebrewStrong = new TextEncoder().encode("H0430");
new Uint8Array(api.memory.buffer, api.usfx_wasm_search_query_ptr(), hebrewStrong.length)
  .set(hebrewStrong);
if (u32(api.usfx_wasm_search(hebrewStrong.length)) !== 0) {
  throw new Error("slot 3 H0430 search failed");
}
const hebrewStrongHits = u32(api.usfx_wasm_search_hit_count());
if (hebrewStrongHits < 1) {
  throw new Error("slot 3 H0430 returned no hits");
}
const hebrewPsalm = routeHash("PSA.3");
if (hebrewPsalm.kind !== 2
    || u32(api.usfx_wasm_render_chapter(hebrewPsalm.book, hebrewPsalm.chapter)) !== 0) {
  throw new Error("slot 3 Psalm 3 did not render");
}
const hebrewPsaHtml = readString(api.usfx_wasm_html_ptr(),
  api.usfx_wasm_html_length());
if (!hebrewPsaHtml.includes('id="V-PSA-3-0"')
    || !/<span class="w" data-v="0"[\s>]/.test(hebrewPsaHtml)) {
  throw new Error("slot 3 Psalm 3 lacks its verse-0 title words and data-v=0");
}
const hebrewMal = findBook("MAL");
const hebrewMalChapters = api.usfx_wasm_chapter_count(hebrewMal);
if (hebrewMalChapters !== 4) {
  throw new Error(`Hebrew MAL has ${hebrewMalChapters} chapters, expected 4`);
}
// Routing integrity: selecting slot 1 again still yields the same Greek MAT 1.
if (u32(api.usfx_wasm_select_slot(1)) !== 1
    || u32(api.usfx_wasm_render_chapter(findBook("MAT"), 0)) !== 0) {
  throw new Error("return to slot 1 failed");
}
const greekAgain = readString(api.usfx_wasm_html_ptr(), api.usfx_wasm_html_length());
if (greekAgain !== greekMatHtml) {
  throw new Error("slot 1 MAT 1 changed after the Hebrew block");
}
if (u32(api.usfx_wasm_select_slot(0)) !== 0) {
  throw new Error("could not return to slot 0 after the Hebrew block");
}

console.log(`fixture bytes: ${fixture.length}`);
console.log(`books: ${bookCount}, GEN chapters: ${genChapters}`);
console.log(`first books: ${bookCodes.slice(0, 5).join(", ")}`);
console.log(`book list: GEN selected open, ${genAnchors.length} GEN + ${
  psaAnchors.length} PSA chapter anchors, FRT plain anchor`);
console.log(`lexicon: ${lexicon.length} bytes, H226 primary=${
  h226.primary.length}, BDB=${h226.scholarly.length}, G26 primary=${
  g26.primary.length}, scholarly=${g26.scholarly.length}`);
console.log(`routes: H2222 kind=${strongRoute.kind}, ROM.14.24 kind=${
  referenceRoute.kind} (ROM ${referenceRoute.book} chapter 14 verse ${
  referenceRoute.verse}), zzz kind=${fallbackRoute.kind} query=${
  fallbackRoute.query}; GLO.0 kind=${gloRoute.kind} book=${gloRoute.book}`);
console.log(`route decode: ${phraseRoute.query} -> ${phraseHits} hits`);
const pagedNext = pagedHtml.match(/<a class="hits-next" href="([^"]+)"/)?.[1];
console.log(`route offset: ${pagedRoute.query}@${pagedRoute.offset} -> ${
  pagedNext ?? "edge"}`);
console.log(`GEN 1 nav: ${genNav}`);
console.log(`FRT nav: ${frtNav}`);
console.log(`MAT 1 prev -> DAG ${dagLastNumber}`);
console.log(`JHN by code: index ${jhnByCode}`);
console.log(`JHN.3.16 -> book ${jhnReference.book}, chapter ${
  api.usfx_wasm_chapter_number(jhnReference.book, jhnReference.chapter)}, verse ${
  jhnReference.verse}; REV.21.14 -> book ${revReference.book}, chapter ${
  api.usfx_wasm_chapter_number(revReference.book, revReference.chapter)}, verse ${
  revReference.verse}`);
console.log(`kingdom hits: ${hitCount} stored (truncated=${truncated}; native exact count is 554)`);
console.log(`Strong's H2222: ${strongCount} hit (PSA 72:6 water); G5368: ${greekCount} hits`);
console.log(`lexicon refs: H1087 card -> #H1086 and #H01086 (padded digits preserved)`);
console.log("popup: H1087 staged in " + popupCapacity
  + " bytes -> word/code/lemma/primary + #H1086; oversized -> BAD_INDEX");
console.log("data-v: KJV MAT 5 wj=3, GEN 2 / PSA 3 nd=LORD verse, PSA 3 d-title=0; "
  + "Hebrew PSA 3 title=0");
console.log(`book list: ${currentMarkers.length} current marker`);
console.log(`sample references: ${references.slice(0, 8).join("; ")}`);
console.log(`GEN last +1 -> ${bookCode(nextBook)} ${
  api.usfx_wasm_chapter_number(nextBook, nextChapter)}; DAG last +1 -> ${
  bookCode(seamBook)} ${api.usfx_wasm_chapter_number(seamBook, seamChapter)}`);
console.log(`timings: compile ${compileMs.toFixed(1)} ms, book list ${
  listMs.toFixed(1)} ms, search ${searchMs.toFixed(1)} ms, hit render ${
  renderSearchMs.toFixed(1)} ms, chapter render ${renderMs.toFixed(1)} ms`);
console.log(`MAT 1 HTML: ${html.length} bytes; hit HTML: ${hitsHtml.length} bytes`);
console.log(`slot 0 (${englishLanguage}): MAT 1 ${html.length} bytes, H2222 -> ${
  strongCount} hit + card`);
console.log(`slot 1 (${greekLanguage}, grcbyz): ${greekFixture.length} bytes, ${
  greekBookCount} books, MAT 1 ${greekMatHtml.length} bytes, G26 -> ${
  greekStrongHits} hits (grcsbl measured 106)`);
const englishTags = (englishMat.match(/data-s="/g) ?? []).length;
const greekTags = (greekMatHtml.match(/data-s="/g) ?? []).length;
console.log(`cross-pane data-s: slot 0 MAT 1 ${englishTags} tags, slot 1 MAT 1 ${
  greekTags} tags`);
console.log(`slot 2 (kjv): ${kjvFixture.length} bytes, ${kjvBookCount} books, compile ${
  kjvCompileMs.toFixed(1)} ms, MAT 24:6 "rumours of wars", G189 -> ${
  kjvStrongHits} hits incl. MAT 24:6`);
console.log(`slot 3 (${hebrewLanguage}, hboMT): ${hebrewFixture.length} bytes, ${
  hebrewBookCount} books, compile ${hebrewCompileMs.toFixed(1)} ms, GEN 1 tagged Hebrew, H0430 -> ${
  hebrewStrongHits} hits, PSA 3 title verse 0, MAL ${hebrewMalChapters} chapters`);
console.log(`memory: ${api.memory.buffer.byteLength} bytes`);
