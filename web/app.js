// app.js — wiring only. C owns search, excerpts, book order, neighbours, and
// the hash grammar. Hash forms (#b=..&c=..&v=.., #H2222, #ROM.14.24, and text
// fallback) are parsed by usfx_route in usfx.h; this file executes the result.
// All navigation, including chapter prev/next, is native reference-hash links;
// no JS-dispatched navigation remains.
//
// SPDX-License-Identifier: MIT
"use strict";
const $ = (id) => document.getElementById(id);
const u32 = (value) => value >>> 0;
const BAD_INDEX = 0xFFFFFFFF;
const FONT_SIZES = [15, 17, 19, 21];
const APP_VERSION = "m7.1";
const FIXTURE_URL = "fixture.usfx.xml";
const FIXTURE_CACHE = "usfx-fixture-v2";
const GREEK_FIXTURE_URL = "greek.usfx.xml";
const GREEK_FIXTURE_CACHE = "usfx-greek-v1";
const HEBREW_FIXTURE_URL = "hebrew.usfx.xml";
const HEBREW_FIXTURE_CACHE = "usfx-hebrew-v1";
const KJV_FIXTURE_URL = "kjv.usfx.xml";
const KJV_FIXTURE_CACHE = "usfx-kjv-v1";
const TRANSLATION_KEY = "usfx-translation";
const TRANSLATIONS = {
  web: { slot: 0, url: FIXTURE_URL, cache: FIXTURE_CACHE, label: "World English Bible" },
  kjv: { slot: 2, url: KJV_FIXTURE_URL, cache: KJV_FIXTURE_CACHE,
         label: "King James Version" },
};
// A real USFX document is megabytes; this floor detects empty or truncated bodies.
const FIXTURE_BYTES_FLOOR = 1024;
const positions = new Map();
const decoder = new TextDecoder("utf-8");
let api = null, abiVersion = null, view = null;
let fontIndex = 1, lastReport = "";
let popupTarget = null, popupPinned = false, hoverTimer = 0;
let lexiconReady = false;
// An uploaded document has no canonical code, so its filename is the only
// honest name we can put in a pane header. Kept per slot: the upload may land
// in either pane, and a later translation switch must not rename it.
const customLabels = {};
// All four slots share ONE 24 MiB input staging buffer. Two overlapping
// compiles would overwrite each other's bytes between staging and the yield,
// so every compile (foreground or background) waits its turn here.
let compileQueue = Promise.resolve();
// Pane 1 shows the chosen full Bible (slot 0 WEB or slot 2 KJV). Pane 2 is
// testament-routed by C: NT reads slot 1 (Greek), everything else slot 3
// (Hebrew). Clicking a pane chooses where searches run.
let searchPane = 0;
const pane2Ready = { 1: false, 3: false };
let originalSlot = 3; // recomputed from the reading book on every render
// Translation choice is reading UI, NOT document state: the hash stays pure so
// #MAT.24.6 renders in whichever Bible the reader chose, and a shared link gives
// recipients their own defaults. Unlike the session-scoped theme/collapse
// chrome, this preference outlives the visit in localStorage.
const fullBibleReady = { 0: false, 2: false };
let translationMode = "auto", readingSlot = 0, currentSlot = 0;
// Results chrome is UI state like the theme toggle: session-scoped and never
// serialized. The document state stays in the hash, so a reload restores the
// same search via the route and only the collapse preference resets.
let resultsCollapsed = false;
// Full Bibles (0/2) share pane 1; original languages (1/3) share pane 2.
const slotHost = (slot) => $(`chapter-${slot === 1 || slot === 3 ? 1 : 0}`);
function loadTranslationMode() {
  try {
    const value = localStorage.getItem(TRANSLATION_KEY);
    return value === "web" || value === "kjv" ? value : "auto";
  } catch (error) {
    return "auto"; // private-mode storage failures degrade to session scope
  }
}
function saveTranslationMode(mode) {
  try { localStorage.setItem(TRANSLATION_KEY, mode); }
  catch (error) { /* Session-scoped only; the select still works this visit. */ }
}
function labelForSlot(slot) {
  return slot === 2 ? TRANSLATIONS.kjv.label : TRANSLATIONS.web.label;
}
function packCode(text) {
  const bytes = new TextEncoder().encode(text);
  if (bytes.length !== 3) return null;
  return bytes[0] | (bytes[1] << 8) | (bytes[2] << 16);
}
// C owns the testament rule; the page only executes its answer. Unknown codes
// return "other" and therefore read from WEB, the full protocanon+deuterocanon.
function testamentSlot(code) {
  const packed = packCode(code);
  if (packed === null) return 0;
  return u32(api.usfx_wasm_code_testament(packed)) === 1 ? 2 : 0;
}
function fullBibleReadySlot(slot) { return fullBibleReady[slot] === true; }
function searchSlot() { return searchPane === 1 ? originalSlot : readingSlot; }
// C owns the testament decision; the page never guesses a language from a code.
function setOriginalSlot(bookIndex) {
  useSlot(readingSlot);
  const code = bookCode(bookIndex);
  const packed = packCode(code);
  originalSlot = packed !== null && u32(api.usfx_wasm_code_testament(packed)) === 1 ? 1 : 3;
}
function setResultsCollapsed(collapsed) {
  resultsCollapsed = collapsed;
  $("results-wrap").classList.toggle("collapsed", collapsed);
  for (const id of ["results-collapse-top", "results-collapse-bottom",
                    "results-expand"]) {
    $(id).setAttribute("aria-expanded", collapsed ? "false" : "true");
  }
}
function setStatus(text, isError) {
  $("status").textContent = text;
  $("status").classList.toggle("error", Boolean(isError));
}
function read(pointer, length) {
  return decoder.decode(new Uint8Array(api.memory.buffer, pointer, length));
}
// Last reading position across visits, saved as "CODE:chapter number" —
// indices are slot-local and the next visit may open a different canon, so a
// code names the same place in either Bible. Values saved by the older
// index-form build predate the second Bible and are ignored. Storage may be
// unavailable (private browsing, blocked); the app then starts at the beginning.
function savedView() {
  try {
    const raw = localStorage.getItem("usfx-view");
    if (!raw) return null;
    const parts = raw.split(":");
    if (parts.length !== 2 || !/^[A-Z0-9]{3}$/.test(parts[0])) return null;
    const number = Number(parts[1]);
    if (!Number.isInteger(number) || number < 0) return null;
    return { code: parts[0], number };
  } catch (error) {
    return null;
  }
}
// Callers keep the reading slot selected: bookCode and chapter_number read
// that selection, so both values come from the document being rendered.
function rememberView(book, chapter) {
  try {
    localStorage.setItem("usfx-view",
        `${bookCode(book)}:${u32(api.usfx_wasm_chapter_number(book, chapter))}`);
  }
  catch (error) { /* Unremembered position is not an error worth reporting. */ }
}
function statusText(status) {
  return read(u32(api.usfx_wasm_status_string_ptr(status)),
              u32(api.usfx_wasm_status_string_length(status)));
}
// The module keeps the diagnostics of the most recent failure; these exports
// read that static storage.
function diagText() {
  const element = u32(api.usfx_wasm_diag_element());
  return `line ${u32(api.usfx_wasm_diag_line())}, column ${u32(api.usfx_wasm_diag_column())}, ` +
         `offset ${u32(api.usfx_wasm_diag_byte_offset())}, element ${read(
             u32(api.usfx_wasm_element_name_ptr(element)),
             u32(api.usfx_wasm_element_name_length(element)))}`;
}
// Every failure funnels here: a short line in the status, plus a structured,
// copy-pasteable report so a reported bug arrives with its evidence.
function showError(stage, message, status) {
  const lines = ["usfx reader error report", `stage: ${stage}`, `reason: ${message}`];
  if (status !== null) lines.push(`status: ${statusText(status)}`, `diag: ${diagText()}`);
  lines.push(`wasm abi: ${abiVersion}`, `app: ${APP_VERSION}`,
             `userAgent: ${navigator.userAgent}`);
  lastReport = lines.join("\n");
  $("error-report").textContent = lastReport;
  $("error-report").hidden = false;
  $("copy-report").hidden = false;
  setStatus(message, true);
}
function hideReport() { $("error-report").hidden = true; $("copy-report").hidden = true; }
function applyNotes() {
  for (const slot of [0, 1]) {
    const section = slotHost(slot).querySelector("section.chapter");
    if (section) section.classList.toggle("show-notes", $("notes").checked);
  }
}
// The popup is a single overlay reused for every word; C renders its markup.
function hideWordPopup() {
  clearTimeout(hoverTimer); hoverTimer = 0; popupTarget = null; popupPinned = false;
  $("word-popup").hidden = true;
  clearCrossHighlight();
}
// CONTRACT: the DECISION is already C's and already rendered. Every word span
// carries class="w" data-s="H####"/"G####" verbatim, and all four documents
// agree on the key FORMAT (letter + 4-digit zero-padded; verified grcbyz
// G0976, KJV H0430, hboMT H0776, and WEB with no unpadded values in the
// file). DATA HONESTY: exact match reports what the source claims, and
// eng-web's assignment is partially misaligned — GEN.1.1 tags "God" H8064
// (H0430 appears nowhere in that file) and MAT.1.1 tags "The" G2424 — so
// WEB hovers sometimes light nothing or the wrong word. That is the data,
// not a matching bug; the KJV translation toggle carries clean tags.
// The correspondence is SAME data-v VERSE + SAME data-s STRING + EXACT match.
// C stamps data-v onto every word (English-primary in the Hebrew slot), so an
// attribute query in the other pane replaces the old sibling walk; repeated
// verse ids are no longer needed to find the matching words at all.
// JS does zero study logic: no normalization, no zero-stripping, no fuzzy or
// positional fallback, no per-testament branching. Words without data-s light
// nothing; unmatched numbers (e.g. Hebrew H0853 object markers with no English
// word) light nothing — honest absence, not an error, so no report block.
// TRIPWIRE: affix-level 9xxx clitics, disambiguated roots like H1234G, and any
// other "smarter" mapping are study content and belong in the converter or a C
// export. If matching logic starts growing here, a decision leaked across the
// boundary.
let crossLit = [];
function clearCrossHighlight() {
  for (const word of crossLit) word.classList.remove("hl");
  crossLit = [];
}
function applyCrossHighlight(word) {
  clearCrossHighlight();
  const code = word && word.dataset.s;
  const verse = word && word.dataset.v;
  if (!code || verse === undefined) return;
  const host = word.closest(".pane") === $("pane-0") ? $("chapter-1") : $("chapter-0");
  // CSS.escape keeps a C-rendered key literal even if a future document uses
  // a code outside the plain letter+digits shape. A verse absent from the
  // other pane (TOB in the Greek NT) simply yields an empty NodeList.
  const selector = `span.w[data-v="${CSS.escape(verse)}"][data-s="${CSS.escape(code)}"]`;
  crossLit = Array.from(host.querySelectorAll(selector));
  for (const match of crossLit) match.classList.add("hl");
}
// C renders the popup markup so arbitrary source text can never become HTML.
// JS only stages [code][word][lemma] bytes and reads back the finished
// fragment; no presentation decision is made here.
function trimUtf8(bytes, max) {
  if (bytes.length <= max) return bytes;
  // Back off to a leading byte; a half-character would decode as U+FFFD.
  let end = Math.max(0, max);
  while (end > 0 && (bytes[end] & 0xC0) === 0x80) end -= 1;
  return bytes.subarray(0, end);
}
function stagePopup(code, word, lemma) {
  const capacity = u32(api.usfx_wasm_popup_scratch_capacity());
  // The code is the lookup key, so it goes in first and is never shortened to
  // make room for free text. Lemma is cut before the word, both last-first at
  // UTF-8 boundaries, so an oversized upload cannot push the code out.
  const codeBytes = trimUtf8(new TextEncoder().encode(code), capacity);
  const wordBudget = capacity - codeBytes.length;
  const wordBytes = trimUtf8(new TextEncoder().encode(word), wordBudget);
  const lemmaBudget = wordBudget - wordBytes.length;
  const lemmaBytes = trimUtf8(new TextEncoder().encode(lemma), lemmaBudget);
  const scratch = new Uint8Array(api.memory.buffer,
      u32(api.usfx_wasm_popup_scratch_ptr()), capacity);
  let offset = 0;
  for (const part of [codeBytes, wordBytes, lemmaBytes]) {
    scratch.set(part, offset);
    offset += part.length;
  }
  return [codeBytes.length, wordBytes.length, lemmaBytes.length];
}
function showWordPopup(word) {
  const popup = $("word-popup");
  const lengths = stagePopup(word.dataset.s || "", word.textContent.trim(),
                             word.dataset.lemma || "");
  const status = u32(api.usfx_wasm_render_lexicon_popup(lengths[0], lengths[1],
                                                        lengths[2]));
  if (status !== 0) return hideWordPopup(); // nothing honest to show
  popup.innerHTML = read(u32(api.usfx_wasm_html_ptr()),
                         u32(api.usfx_wasm_html_length()));
  popup.hidden = false;
  const rect = word.getBoundingClientRect(), box = popup.getBoundingClientRect(), m = 8;
  const left = Math.max(m, Math.min(rect.left + rect.width / 2 - box.width / 2,
                                    window.innerWidth - box.width - m));
  // Prefer above the word; use below when the viewport has no room there.
  const above = rect.top - box.height - m;
  const top = above >= m ? above : rect.bottom + m;
  popup.style.left = `${left + window.scrollX}px`;
  popup.style.top = `${top + window.scrollY}px`;
  popupTarget = word;
}

// The lexicon is optional: a failed fetch leaves C to render a popup without
// definitions. The cache is separate from the Bible fixture so the two can age
// independently. A relative URL keeps the app working under any site prefix.
async function loadLexicon() {
  lexiconReady = false;
  try {
    let response;
    if ("caches" in window) {
      const cache = await caches.open("usfx-lexicon-v1");
      response = await cache.match("lexicon.bin");
      if (!response) {
        response = await fetch("lexicon.bin", { cache: "no-store" });
        if (!response.ok) return;
        await cache.put("lexicon.bin", response.clone());
      }
    } else {
      response = await fetch("lexicon.bin", { cache: "no-store" });
      if (!response.ok) return;
    }
    const bytes = new Uint8Array(await response.arrayBuffer());
    const capacity = u32(api.usfx_wasm_lexicon_capacity());
    if (bytes.length === 0 || bytes.length > capacity) return;
    new Uint8Array(api.memory.buffer, u32(api.usfx_wasm_lexicon_ptr()), bytes.length).set(bytes);
    lexiconReady = u32(api.usfx_wasm_lexicon_ready(bytes.length)) === 1;
  } catch (error) { lexiconReady = false; }
}
// Code-based links are slot-independent: the same #JHN.1 renders in either
// Bible, so a reload or a shared link never reinterprets indices against a
// different canon. Callers keep the reading slot selected so the code and
// the chapter number come from the document the indices belong to.
function go(book, chapter, verse = 0) {
  const reference =
      `${bookCode(book)}.${u32(api.usfx_wasm_chapter_number(book, chapter))}`;
  const hash = `#${reference}${verse > 0 ? `.${verse}` : ""}`;
  if (location.hash === hash) route();
  else location.hash = hash;
}
function bookIndexByCode(code) {
  const bytes = new TextEncoder().encode(code);
  if (bytes.length > u32(api.usfx_wasm_search_query_capacity())) return BAD_INDEX;
  new Uint8Array(api.memory.buffer, u32(api.usfx_wasm_search_query_ptr()), bytes.length).set(bytes);
  return u32(api.usfx_wasm_book_index_of_code(bytes.length));
}
// Auto mode spans WEB (OT + deuterocanon) and KJV (NT) as one Bible. Once
// WEB is loaded, render the sidebar from its 83-book canon even while reading
// an NT chapter in KJV so deuterocanonical books stay reachable in navigation.
function useFullAutoSidebar() {
  return translationMode === "auto" && readingSlot !== 0
      && fullBibleReadySlot(0) && !customLabels[0] && !customLabels[readingSlot];
}
function mapReferenceToSlot0(selected, chapter) {
  if (selected === BAD_INDEX || chapter === BAD_INDEX) return [BAD_INDEX, BAD_INDEX];
  useSlot(readingSlot);
  const number = u32(api.usfx_wasm_chapter_number(selected, chapter));
  const bytes = new TextEncoder().encode(`${bookCode(selected)}.${number}`);
  useSlot(0);
  if (bytes.length > u32(api.usfx_wasm_search_query_capacity())) return [BAD_INDEX, BAD_INDEX];
  new Uint8Array(api.memory.buffer, u32(api.usfx_wasm_search_query_ptr()),
                 bytes.length).set(bytes);
  if (u32(api.usfx_wasm_find_reference(bytes.length)) !== 1) return [BAD_INDEX, BAD_INDEX];
  return [u32(api.usfx_wasm_ref_book_index()), u32(api.usfx_wasm_ref_chapter_index())];
}
function renderBooks(selected, chapter) {
  const prior = currentSlot;
  let book = selected, ch = chapter;
  if (useFullAutoSidebar()) {
    [book, ch] = mapReferenceToSlot0(selected, chapter);
    useSlot(0);
  }
  const status = u32(api.usfx_wasm_render_book_list(book, ch));
  if (status !== 0) {
    showError("render-book-list",
        `${statusText(status)} while rendering the book list.`, status);
    if (currentSlot !== prior) useSlot(prior);
    return;
  }
  const html = read(u32(api.usfx_wasm_html_ptr()), u32(api.usfx_wasm_html_length()));
  if (currentSlot !== prior) useSlot(prior);
  $("books").innerHTML = html;
}
// The raw book code for a book index in the currently selected slot. Callers
// select the slot first; the exports read that selection, so call order is part
// of the contract.
function bookCode(bookIndex) {
  return read(u32(api.usfx_wasm_book_code_ptr(bookIndex)),
              u32(api.usfx_wasm_book_code_length(bookIndex)));
}

function defaultView() {
  useSlot(readingSlot); // context comes from whichever full Bible is reading
  const saved = savedView();
  if (saved) {
    // Resolve the saved code against the reading Bible; a translation that
    // lacks the book (Tobit saved in WEB, opening pinned KJV) falls through
    // to John below rather than inventing a position.
    const bytes = new TextEncoder().encode(`${saved.code}.${saved.number}`);
    if (bytes.length <= u32(api.usfx_wasm_search_query_capacity())) {
      new Uint8Array(api.memory.buffer, u32(api.usfx_wasm_search_query_ptr()),
                     bytes.length).set(bytes);
      if (u32(api.usfx_wasm_find_reference(bytes.length)) === 1) {
        return [u32(api.usfx_wasm_ref_book_index()),
                u32(api.usfx_wasm_ref_chapter_index()),
                u32(api.usfx_wasm_ref_verse_number())];
      }
    }
  }
  // The sentinel covers both "translation lacks John" and "document not ready";
  // book 0 is now a readable preface, so it is the safe fallback.
  const jhn = bookIndexByCode("JHN");
  return [jhn === BAD_INDEX ? 0 : jhn, 0, 0];
}
function bootstrap() {
  const start = defaultView();
  go(start[0], start[1], start[2]);
}
// Selection is a call-order contract with C, not a UI choice. Rendering both
// panes must switch slots without silently moving the reader's chosen search
// pane, so this function owns NO visible state at all.
function useSlot(slot) {
  const selected = u32(api.usfx_wasm_select_slot(slot));
  if (selected !== slot) return showError("select-slot", `Slot ${slot} is unavailable.`, null);
  currentSlot = slot;
}
// Only a pane click changes which pane searches target. The visible border and
// label follow that choice, never the transient slot a render just used.
function reflectPaneChoice() {
  $("pane-0").classList.toggle("selected", searchPane === 0);
  $("pane-1").classList.toggle("selected", searchPane === 1);
  $("search-target").textContent = `pane ${searchPane + 1}`;
}
function choosePane(pane) {
  searchPane = pane;
  reflectPaneChoice();
  useSlot(pane === 1 ? originalSlot : readingSlot);
}
function paneIdentity(slot) {
  const language = read(u32(api.usfx_wasm_language_code_ptr()),
                        u32(api.usfx_wasm_language_code_length()));
  // Pane 1 names WHICH Bible is reading (both full Bibles are "eng"); pane 2
  // keeps the language code, since its original-language text is fixed.
  $(`pane-${slot}-language`).textContent =
      slot === 1 ? (language || `pane ${slot + 1}`) : labelForSlot(readingSlot);
  // C exposes a language code, not an editorial name. Pane 1 follows the
  // chosen translation (or an uploaded file's name); pane 2 follows the
  // testament C routed, so the name always matches the bytes on screen.
  const name = slot === 0
      ? (customLabels[readingSlot] || (readingSlot === 2 ? "KJV" : "WEB"))
      : (customLabels[originalSlot] || (originalSlot === 1
          ? "1904 Patriarchal Greek NT (grcbyz)" : "Hebrew MT (TAHOT)"));
  $(`pane-${slot}-name`).textContent = name;
  const ready = slot === 1 || slot === 3
      ? pane2Ready[originalSlot] : fullBibleReadySlot(readingSlot);
  $(`pane-${slot}-state`).textContent = ready ? "" : "not loaded";
}
// Pane 2 is addressed by the chapter C just rendered in the reading slot,
// never by raw hash bytes: a b= index is slot-local and a lower-case code is
// not what C stores. Only the resolved code and chapter number are portable.
function renderPane2(reference) {
  useSlot(originalSlot);
  const paneHost = slotHost(1);
  const language = read(u32(api.usfx_wasm_language_code_ptr()),
                        u32(api.usfx_wasm_language_code_length()));
  // C decides the script direction from the loaded document's language code.
  paneHost.dir = language === "hbo" ? "rtl" : "ltr";
  if (!pane2Ready[originalSlot]) {
    paneHost.innerHTML = '<p class="pane-note">not loaded</p>';
  } else {
    const bytes = new TextEncoder().encode(reference);
    if (bytes.length > u32(api.usfx_wasm_search_query_capacity())) {
      paneHost.innerHTML = '<p class="pane-note">reference too long for this pane</p>';
    } else {
      new Uint8Array(api.memory.buffer, u32(api.usfx_wasm_search_query_ptr()),
                     bytes.length).set(bytes);
      const found = u32(api.usfx_wasm_find_reference(bytes.length));
      if (found !== 1) {
        paneHost.innerHTML = '<p class="pane-note">not in this translation</p>';
      } else {
        const paneStatus = u32(api.usfx_wasm_render_chapter(
            u32(api.usfx_wasm_ref_book_index()),
            u32(api.usfx_wasm_ref_chapter_index())));
        if (paneStatus !== 0) {
          showError("render-pane-2",
              `${statusText(paneStatus)} while rendering pane 2.`, paneStatus);
        } else {
          paneHost.innerHTML = read(u32(api.usfx_wasm_html_ptr()),
                                    u32(api.usfx_wasm_html_length()));
        }
      }
    }
  }
  paneIdentity(1);
}
function clearVerseTargets() {
  for (const host of [$("chapter-0"), $("chapter-1")]) {
    for (const marker of host.querySelectorAll(".verse.verse-target")) {
      marker.classList.remove("verse-target");
    }
  }
}
function revealVerse(verse) {
  clearVerseTargets();
  const selector = `.verse[data-verse-number="${CSS.escape(String(verse))}"]`;
  for (const host of [$("chapter-0"), $("chapter-1")]) {
    const marker = host.querySelector(selector);
    if (marker) marker.classList.add("verse-target");
  }
  // Pane 1 reads; pane 2 is the fallback when its canon omits the verse. A
  // pane with its own scroll box needs its own scrollTop as well:
  // scrollIntoView moves the page, not an independently scrollable container.
  const target = $("chapter-0").querySelector(selector)
      || $("chapter-1").querySelector(selector);
  if (!target) return;
  target.scrollIntoView({ block: "start" });
  const pane = target.closest(".pane");
  if (pane && pane.scrollHeight > pane.clientHeight) {
    pane.scrollTop += target.getBoundingClientRect().top
        - pane.getBoundingClientRect().top;
  }
}
function showChapter(book, chapter, verse) {
  if (view) positions.set(`${view[0]}:${view[1]}`, window.scrollY);
  const returnSlot = currentSlot;
  useSlot(readingSlot);
  setOriginalSlot(book); // C routes pane 2 by the reading book's testament
  if (!fullBibleReadySlot(readingSlot)) {
    // The other full Bible is still loading; say so instead of showing stale
    // text from a different translation.
    slotHost(0).innerHTML = '<p class="loading">Loading translation…</p>';
    setStatus(`Loading ${labelForSlot(readingSlot)}…`, false);
    return;
  }
  const status = u32(api.usfx_wasm_render_chapter(book, chapter));
  if (status === BAD_INDEX) {
    return showError("render-chapter", "Chapter index is out of range.", null);
  }
  if (status !== 0) {
    return showError("render-chapter",
        `${statusText(status)} while rendering the chapter.`, status);
  }
  slotHost(0).innerHTML = read(u32(api.usfx_wasm_html_ptr()), u32(api.usfx_wasm_html_length()));
  paneIdentity(0);
  const navStatus = u32(api.usfx_wasm_render_chapter_nav(book, chapter));
  if (navStatus !== 0) {
    return showError("render-chapter-nav",
        `${statusText(navStatus)} while rendering chapter navigation.`, navStatus);
  }
  $("chapter-nav").innerHTML = read(u32(api.usfx_wasm_html_ptr()),
                                    api.usfx_wasm_html_length());
  renderBooks(book, chapter); // book list and nav follow the reading slot
  rememberView(book, chapter); // still in the reading slot, so the code reads it
  const reference = `${bookCode(book)}.${u32(api.usfx_wasm_chapter_number(book, chapter))}`;
  renderPane2(reference);
  useSlot(returnSlot);
  view = [book, chapter, verse];
  hideWordPopup();
  hideReport();
  applyNotes();
  if (verse > 0) return revealVerse(verse);
  requestAnimationFrame(() => window.scrollTo(0, positions.get(`${book}:${chapter}`) ?? 0));
}
// The Auto entry book when the hash names no book of its own: the saved
// position, else John. A bare three-letter token can be a Strong's query
// rather than a book, so only a dotted reference (#MAT.24.6) trusts the
// token. C's code lookup compares raw bytes, so /i here only tolerates sloppy
// links; the token is upper-cased before any C lookup sees it.
function autoBookCode() {
  const raw = location.hash.slice(1);
  const token = raw.split(".")[0];
  if (/^[A-Z0-9]{3}$/i.test(token) && raw.includes(".")) return token.toUpperCase();
  const saved = savedView();
  if (saved) return saved.code;
  return "JHN";
}
function routeSlotFromHash() {
  if (translationMode !== "auto") return TRANSLATIONS[translationMode].slot;
  const raw = location.hash.slice(1);
  // Legacy #b=N links predate the second Bible: their indices are WEB canon.
  if (raw.startsWith("b=")) return 0;
  // Strong's queries follow the reading pane, exactly like box-typed searches.
  if (/^[GH]?\d+$/i.test(raw)) return readingSlot;
  const token = raw.split(".")[0];
  // A bare three-letter token is usually a Strong's search, not a book. Only
  // a dotted CODE.N[.V] is a view; upper-case before C's byte-exact lookup.
  if (raw.includes(".") && /^[A-Z0-9]{3}$/i.test(token)) {
    return testamentSlot(token.toUpperCase());
  }
  // Text searches and the empty hash keep the current reading Bible, so a
  // pure hash never carries translation state.
  return readingSlot;
}
function route() {
  if (!api) return;
  readingSlot = routeSlotFromHash();
  useSlot(readingSlot);
  // An unready slot has no books yet; say so in pane 1 rather than leaving a
  // blank page that looks like a broken reader.
  if (!fullBibleReadySlot(readingSlot) || u32(api.usfx_wasm_book_count()) === 0) {
    const loading = !fullBibleReadySlot(readingSlot);
    slotHost(0).innerHTML = loading
        ? '<p class="loading">Loading translation…</p>'
        : '<p class="pane-note">translation has no books</p>';
    setStatus(loading ? `Loading ${labelForSlot(readingSlot)}…`
                      : `${labelForSlot(readingSlot)} has no books.`, !loading);
    return;
  }
  if (!location.hash || location.hash === "#") return bootstrap();
  const bytes = new TextEncoder().encode(location.hash.slice(1));
  const capacity = u32(api.usfx_wasm_search_query_capacity());
  if (bytes.length > capacity) return showError("route",
      `Hash is ${bytes.length} bytes; the limit is ${capacity}.`, null);
  new Uint8Array(api.memory.buffer, u32(api.usfx_wasm_search_query_ptr()), bytes.length).set(bytes);
  const kind = u32(api.usfx_wasm_route(bytes.length));
  if (kind === BAD_INDEX) return showError("route", "Hash could not be routed.", null);
  if (kind === 3) { // USFX_ROUTE_SEARCH
    // A search route replaces the reading context; a popup anchored to the
    // old verse would dangle over unrelated hits.
    hideWordPopup();
    $("search").value = read(u32(api.usfx_wasm_route_query_ptr()),
                            u32(api.usfx_wasm_route_query_length()));
    useSlot(searchSlot()); // search follows the reading pane (or Greek pane 2)
    if (!runSearch()) return;
    if (view === null) {
      // Keep the hash as the search, but give a cold-open page reading context.
      const start = defaultView();
      showChapter(start[0], start[1], start[2]);
    }
    $("results").scrollIntoView({ block: "start" });
    return;
  }
  let target;
  if (kind === 2) { // USFX_ROUTE_VIEW; C already clamped
    target = [u32(api.usfx_wasm_route_book_index()),
              u32(api.usfx_wasm_route_chapter_index()),
              u32(api.usfx_wasm_route_verse_number())];
  } else {
    // DEFAULT cannot arrive for a non-empty hash; preserve the old guard shape.
    target = [0, 0, 0];
  }
  // showChapter derives pane 2's reference from the resolved reading-slot
  // chapter; the raw hash bytes are deliberately not reused here.
  showChapter(target[0], target[1], target[2]);
}
// One input staging buffer is shared by all four slots, so compiles are
// strictly serial. A rejected job must not poison the queue for later loads.
function queueCompile(slot, bytes, label, foreground) {
  const job = compileQueue.then(() => compileInto(slot, bytes, label, foreground));
  compileQueue = job.catch(() => { /* keep the queue alive after a failure */ });
  return job;
}
// A foreground compile owns its pane: progress shows there and the old
// document's results and report retire. A background compile stays invisible —
// the reader is mid-verse in the other Bible and must not see a flash.
async function compileInto(slot, bytes, label, foreground) {
  if (!api) return false;
  useSlot(slot);
  if (bytes.length === 0) {
    showError("load-input", "The document is empty (0 bytes).", null);
    return false;
  }
  const capacity = u32(api.usfx_wasm_input_capacity());
  if (bytes.length > capacity) {
    setStatus(`${bytes.length} bytes exceed this slot's ${capacity}-byte input.`, true);
    return false;
  }
  new Uint8Array(api.memory.buffer, u32(api.usfx_wasm_input_ptr()),
                 bytes.length).set(bytes);
  // Yield once so the browser paints the compiling state; compile is sync.
  if (foreground) {
    slotHost(slot).innerHTML = '<p class="loading">Compiling document…</p>';
    setStatus(`Compiling ${bytes.length} bytes into ${label}…`, false);
  }
  const pane2 = slot === 1 || slot === 3;
  if (pane2) pane2Ready[slot] = false; else fullBibleReady[slot] = false;
  await new Promise((resolve) => setTimeout(resolve, 0));
  // Re-assert the slot: a pane click or route can run during this yield. The
  // compile must land in the slot this call staged its bytes into.
  useSlot(slot);
  const status = u32(api.usfx_wasm_compile(bytes.length));
  if (status !== 0) {
    showError("compile", `${statusText(status)} while compiling ${label}.`, status);
    return false;
  }
  if (pane2) pane2Ready[slot] = true; else fullBibleReady[slot] = true;
  if (foreground) setStatus(`${label} ready (${bytes.length} bytes).`, false);
  if (foreground) {
    hideReport();
    $("results").textContent = "";
    $("results-wrap").hidden = true; // a new document has no results yet
  }
  return true;
}
// An uploaded document may not contain the reference in the address bar. Ask
// C to route the hash BEFORE painting: an absent code would otherwise fall
// through to a literal text search of the string "TOB.1".
function hashResolvesAsView() {
  useSlot(readingSlot);
  const raw = location.hash.slice(1);
  if (!raw) return false; // no hash is no view; land on the uploaded book 0
  const bytes = new TextEncoder().encode(raw);
  if (bytes.length > u32(api.usfx_wasm_search_query_capacity())) return false;
  new Uint8Array(api.memory.buffer, u32(api.usfx_wasm_search_query_ptr()),
                 bytes.length).set(bytes);
  return u32(api.usfx_wasm_route(bytes.length)) === 2; // USFX_ROUTE_VIEW
}
async function loadBytes(bytes, label) {
  if (!api) return false;
  hideWordPopup();
  const slot = searchSlot();
  const name = label || "Uploaded XML";
  const display = slot === 1 ? "Greek pane"
      : slot === 3 ? "Hebrew OT" : name;
  if (!(await queueCompile(slot, bytes, display, true))) return false;
  customLabels[slot] = name; // only a successful compile earns a pane name
  if (!hashResolvesAsView()) {
    useSlot(readingSlot);
    go(0, 0); // book and chapter by INDEX; hash navigation does the rest
    return true;
  }
  route();
  return true;
}
async function installTranslation(key, foreground) {
  const translation = TRANSLATIONS[key];
  const bytes = await fixtureBytes(translation.url, translation.cache);
  return queueCompile(translation.slot, bytes, translation.label, foreground);
}
function runSearch() {
  const bytes = new TextEncoder().encode($("search").value);
  if (bytes.length > u32(api.usfx_wasm_search_query_capacity())) {
    setStatus(`Search query is ${bytes.length} bytes; the limit is ${
      u32(api.usfx_wasm_search_query_capacity())}.`, true);
    return false;
  }
  new Uint8Array(api.memory.buffer, u32(api.usfx_wasm_search_query_ptr()),
                 bytes.length).set(bytes);
  const status = u32(api.usfx_wasm_search(bytes.length));
  if (status !== 0) {
    showError("search", `${statusText(status)} while searching.`, status);
    return false;
  }
  const rendered = u32(api.usfx_wasm_render_search_hits());
  if (rendered !== 0) {
    showError("render-search-hits",
        `${statusText(rendered)} while rendering search hits.`, rendered);
    return false;
  }
  hideReport();
  $("results-wrap").hidden = false;
  setResultsCollapsed(false);
  $("results").innerHTML = read(u32(api.usfx_wasm_html_ptr()), u32(api.usfx_wasm_html_length()));
  const count = u32(api.usfx_wasm_search_hit_count());
  const truncated = u32(api.usfx_wasm_search_truncated());
  const pane = `pane ${searchPane + 1}`;
  setStatus(count === 0 ? `No matches in ${pane}.`
    : `${count} match${count === 1 ? "" : "es"} in ${pane}${
      truncated ? " (first page)" : ""}.`, false);
  return true;
}
async function fixtureBytes(url, cacheName) {
  const cached = await fixtureFromCache(url, cacheName);
  if (cached) return cached;
  const fresh = await fixtureFromNetwork(url);
  await rememberFixture(url, cacheName, fresh);
  return fresh;
}
async function fixtureFromCache(url, cacheName) {
  if (!("caches" in window)) return null;
  try {
    const cache = await caches.open(cacheName);
    const hit = await cache.match(url);
    if (!hit) return null;
    const bytes = new Uint8Array(await hit.arrayBuffer());
    if (bytes.length < FIXTURE_BYTES_FLOOR) {
      // A poisoned or partial entry heals by deleting and refetching.
      await cache.delete(url);
      return null;
    }
    return bytes;
  } catch (error) {
    // Private windows and blocked storage land here; use the network.
    return null;
  }
}
async function fixtureFromNetwork(url) {
  const response = await fetch(url, { cache: "no-store" });
  if (!response.ok) throw new Error(`HTTP ${response.status}`);
  const bytes = new Uint8Array(await response.arrayBuffer());
  if (bytes.length < FIXTURE_BYTES_FLOOR) {
    throw new Error(`received ${bytes.length} bytes (content-length ${
      response.headers.get("content-length") ?? "absent"})`);
  }
  return bytes;
}
async function rememberFixture(url, cacheName, bytes) {
  if (!("caches" in window)) return;
  try {
    const cache = await caches.open(cacheName);
    // A fresh Response from validated bytes sidesteps browser rejections of
    // the original no-store response.
    await cache.put(url, new Response(bytes, { headers: { "Content-Type": "application/xml" } }));
  } catch (error) { /* Uncached is fine; every load refetches. */ }
}
// A background compile must not repaint the reader's verse. C decides which
// slot each pane reads; refresh only the pane that depends on the slot that
// just finished compiling.
function refreshAfterBackground(slot) {
  const prior = currentSlot;
  if (slot === 1 || slot === 3) {
    if (slot === originalSlot && view !== null) {
      useSlot(readingSlot);
      const number = u32(api.usfx_wasm_chapter_number(view[0], view[1]));
      renderPane2(`${bookCode(view[0])}.${number}`);
      applyNotes();
      if (view[2] > 0) {
        const sel = `.verse[data-verse-number="${CSS.escape(String(view[2]))}"]`;
        const marker = $("chapter-1").querySelector(sel);
        if (marker) marker.classList.add("verse-target");
      }
    }
  } else if (slot === readingSlot) {
    route();
  } else if (slot === 0 && useFullAutoSidebar()) {
    renderBooks(view ? view[0] : BAD_INDEX, view ? view[1] : BAD_INDEX);
  }
  useSlot(prior);
}
// The two original-language texts load invisibly after the primary Bible: no
// pane flashes and no results are wiped. A failed fetch leaves an honest state.
async function backgroundSlot(slot, url, cacheName, label) {
  const returnPane = searchPane;
  const returnSlot = currentSlot;
  try {
    const bytes = await fixtureBytes(url, cacheName);
    await queueCompile(slot, bytes, label, false);
  } catch (error) {
    pane2Ready[slot] = false;
    if (slot === originalSlot) {
      slotHost(1).innerHTML = '<p class="pane-note">not loaded</p>';
      $("pane-1-state").textContent = "not loaded";
    }
    setStatus(`${label} not loaded (${error.message}).`, false);
  } finally {
    // A pane click during the fetch wins; do not restore a stale selection.
    if (searchPane === returnPane) useSlot(returnSlot);
  }
  if (pane2Ready[slot]) refreshAfterBackground(slot);
}
function entrySlot() {
  if (translationMode !== "auto") return TRANSLATIONS[translationMode].slot;
  // Legacy index links are WEB canon; everything else follows the entry
  // book's testament so the first paint is the Bible the reader opens.
  if (location.hash.slice(1).startsWith("b=")) return 0;
  return testamentSlot(autoBookCode());
}
// Capture the book identity BEFORE changing slots: b=N indices are slot-local,
// but the chapter NUMBER and the code identify the same place in any Bible.
// label is the reference the reader asked for; resolved is canonical for C.
function currentReference() {
  const raw = location.hash.slice(1);
  const token = raw.split(".")[0];
  if (raw.includes(".") && /^[A-Z0-9]{3}$/i.test(token)) {
    const code = token.toUpperCase();
    return { code, label: raw, resolved: `${code}${raw.slice(3)}` };
  }
  if (!view) return null;
  useSlot(readingSlot);
  const number = u32(api.usfx_wasm_chapter_number(view[0], view[1]));
  const code = bookCode(view[0]);
  const label = `${code}.${number}${view[2] > 0 ? `.${view[2]}` : ""}`;
  return { code, number, verse: view[2], label, resolved: label };
}
// Absence is a fact about a translation, not a routing error. Say so in pane 1
// and refresh header/books so the old Bible's text cannot masquerade as the
// new one's. Hash text is data, so it goes in through textContent.
function showMissingReference(reference, translationLabel) {
  const text = `${translationLabel} does not contain ${reference.label}.`;
  useSlot(readingSlot);
  renderBooks(BAD_INDEX, BAD_INDEX);
  paneIdentity(0);
  const note = document.createElement("p");
  note.className = "pane-note";
  note.textContent = text;
  slotHost(0).replaceChildren(note);
  $("chapter-nav").replaceChildren();
  slotHost(1).innerHTML = '<p class="pane-note">not in this translation</p>';
  paneIdentity(1);
  view = null; // old indices belong to the old slot and must not be reused
  hideWordPopup();
  setStatus(text, false);
}
// Re-resolve the same book into the new slot without touching the hash.
function rerouteInPlace(reference) {
  const raw = location.hash.slice(1);
  const token = raw.split(".")[0];
  const dotted = raw.includes(".") && /^[A-Z0-9]{3}$/i.test(token);
  if (!dotted && !raw.startsWith("b=")) return route();
  if (!reference || !reference.resolved) return route();
  useSlot(readingSlot);
  const bytes = new TextEncoder().encode(reference.resolved);
  if (bytes.length > u32(api.usfx_wasm_search_query_capacity())) {
    return showError("translation", "Reference is too long for this translation.", null);
  }
  new Uint8Array(api.memory.buffer, u32(api.usfx_wasm_search_query_ptr()),
                 bytes.length).set(bytes);
  if (u32(api.usfx_wasm_find_reference(bytes.length)) !== 1) {
    return showMissingReference(reference, labelForSlot(readingSlot));
  }
  showChapter(u32(api.usfx_wasm_ref_book_index()),
              u32(api.usfx_wasm_ref_chapter_index()),
              u32(api.usfx_wasm_ref_verse_number()));
}
async function switchTranslation(mode) {
  const reference = currentReference(); // from the OLD slot, before switching
  translationMode = mode;
  saveTranslationMode(mode);
  const slot = mode === "auto"
      ? (reference ? testamentSlot(reference.code)
                   : testamentSlot(autoBookCode()))
      : TRANSLATIONS[mode].slot;
  if (!fullBibleReadySlot(slot)) {
    setStatus(`Loading ${labelForSlot(slot)}…`, false);
    try {
      if (!(await installTranslation(slot === 0 ? "web" : "kjv", true))) return;
    } catch (error) {
      return showError("load-fixture",
          `${labelForSlot(slot)} could not be loaded (${error.message}).`, null);
    }
  }
  readingSlot = slot;
  rerouteInPlace(reference);
}
async function backgroundTranslation(key) {
  // Invisible: only a finished slot that is actually reading gets a route().
  const slot = TRANSLATIONS[key].slot;
  try {
    if (await installTranslation(key, false)) refreshAfterBackground(slot);
  } catch (error) {
    showError("load-fixture",
        `${TRANSLATIONS[key].label} could not be loaded (${error.message}).`, null);
  }
}
async function startup() {
  const first = entrySlot();
  readingSlot = first;
  const firstKey = first === 0 ? "web" : "kjv";
  const otherKey = first === 0 ? "kjv" : "web";
  slotHost(0).innerHTML = '<p class="loading">Loading translation…</p>';
  slotHost(1).innerHTML = '<p class="pane-note">not loaded</p>';
  try {
    if (!(await installTranslation(firstKey, true))) return;
    $("file-label").classList.remove("attention");
    route(); // first paint in the entry book's own translation
    // Pane 2's two documents load invisibly; C's routing decides which is shown.
    backgroundSlot(1, GREEK_FIXTURE_URL, GREEK_FIXTURE_CACHE, "Greek NT");
    backgroundSlot(3, HEBREW_FIXTURE_URL, HEBREW_FIXTURE_CACHE, "Hebrew OT");
    backgroundTranslation(otherKey); // both full Bibles resident for crossings
  } catch (error) {
    const stage = u32(api.usfx_wasm_book_count()) > 0 ? "route" : "load-fixture";
    if (stage === "load-fixture") {
      $("file-label").classList.add("attention");
      showError(stage, `Default translation could not be loaded (${error.message}).`, null);
    } else {
      showError(stage, `Startup navigation failed (${error.message}).`, null);
    }
  }
}
async function instantiate() {
  if (typeof WebAssembly.instantiateStreaming === "function")
    return (await WebAssembly.instantiateStreaming(fetch("usfx.wasm"), {})).instance;
  const bytes = await (await fetch("usfx.wasm")).arrayBuffer();
  return (await WebAssembly.instantiate(bytes, {})).instance;
}
function wireHeaderControls() {
  $("copy-report").addEventListener("click", async () => {
    try { await navigator.clipboard.writeText(lastReport); setStatus("Report copied.", false); }
    catch (error) { setStatus("Could not copy the report.", true); }
  });
  $("file").addEventListener("change", async () => {
    if ($("file").files.length === 0) return;
    const file = $("file").files[0];
    await loadBytes(new Uint8Array(await file.arrayBuffer()), file.name);
  });
  $("search-form").addEventListener("submit", (event) => {
    event.preventDefault();
    const value = $("search").value.trim();
    if (!value) return;
    const hash = `#${value}`;
    if (location.hash === hash) route(); else location.hash = hash;
  });
  for (const id of ["results-collapse-top", "results-collapse-bottom",
                    "results-expand"]) {
    $(id).addEventListener("click", () => setResultsCollapsed(id !== "results-expand"));
  }
  $("notes").addEventListener("change", applyNotes);
  $("theme").addEventListener("change", () => {
    const value = $("theme").value;
    if (value === "auto") delete document.documentElement.dataset.theme;
    else document.documentElement.dataset.theme = value;
  });
  const setFont = (delta) => {
    fontIndex = Math.max(0, Math.min(FONT_SIZES.length - 1, fontIndex + delta));
    document.documentElement.style.setProperty("--reading-size", `${FONT_SIZES[fontIndex]}px`);
  };
  $("font-down").addEventListener("click", () => setFont(-1));
  $("font-up").addEventListener("click", () => setFont(1));
  $("copy-link").addEventListener("click", async () => {
    try { await navigator.clipboard.writeText(location.href); setStatus("Link copied.", false); }
    catch (error) { setStatus("Could not copy the link.", true); }
  });
  $("translation").value = translationMode;
  $("translation").addEventListener("change", (event) => switchTranslation(event.target.value));
}
function wireReadingEvents() {
  // Hover is delayed briefly so sweeping across a verse does not flash a
  // popup for every word. Pinned clicks bypass the delay and ignore hover.
  const wordEvent = (event) => event.target.closest("span.w[data-s]");
  $("panes").addEventListener("mouseover", (event) => {
    const word = wordEvent(event);
    if (!word || popupPinned || word === popupTarget) return;
    clearTimeout(hoverTimer);
    hoverTimer = setTimeout(() => { if (!popupPinned) showWordPopup(word); }, 100);
  });
  $("panes").addEventListener("mouseout", (event) => {
    const word = wordEvent(event);
    const next = event.relatedTarget;
    if (!word || popupPinned) return;
    if (next && (word.contains(next) || $("word-popup").contains(next))) {
      clearTimeout(hoverTimer); return;
    }
    hideWordPopup();
  });
  $("word-popup").addEventListener("mouseout", (event) => {
    const next = event.relatedTarget;
    if (popupPinned || (next && (event.currentTarget.contains(next)
        || (popupTarget && popupTarget.contains(next))))) return;
    hideWordPopup();
  });
  window.addEventListener("scroll", hideWordPopup, { passive: true });
  window.addEventListener("resize", hideWordPopup);
  document.addEventListener("keydown", (event) => {
    if (event.key === "Escape") hideWordPopup(); });
  document.addEventListener("click", (event) => {
    const word = event.target.closest("span.w[data-s]");
    if (word) {
      if (popupTarget === word && popupPinned) hideWordPopup();
      else { showWordPopup(word); popupPinned = true; }
      return;
    }
    if (!$("word-popup").contains(event.target)) hideWordPopup();
  });
  // Highlight follows the pointer only, decoupled from the pinned popup. Two
  // delegated listeners per host; out-then-over handles adjacent words.
  for (const host of [$("chapter-0"), $("chapter-1")]) {
    host.addEventListener("pointerover", (event) => {
      const word = event.target.closest("span.w[data-s]");
      if (word) applyCrossHighlight(word);
    });
    host.addEventListener("pointerout", clearCrossHighlight);
  }
  window.addEventListener("hashchange", route);
  for (const slot of [0, 1]) {
    $(`pane-${slot}`).addEventListener("click", () => choosePane(slot));
  }
}
async function init() {
  try {
    api = (await instantiate()).exports;
    abiVersion = u32(api.usfx_wasm_init());
    if (abiVersion !== 1) {
      return showError("load-wasm", "usfx.wasm has an incompatible ABI version.", null);
    }
    translationMode = loadTranslationMode();
    wireHeaderControls();
    wireReadingEvents();
    reflectPaneChoice();
    loadLexicon();
    startup();
  } catch (error) {
    return showError("load-wasm", `Could not load usfx.wasm (${error.message}).`, null);
  }
}
init();
