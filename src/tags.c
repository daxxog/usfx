// tags.c — the closed USFX vocabulary: name lookup tables.
//
// The vocabulary is fixed by the USFX schema (cache/usfx.xsd): 115 element
// names and 26 attribute names. Lookup is a switch on the first byte followed
// by a length check and memcmp within that letter, so the common case is one
// predictable jump plus one or two short comparisons. A hash table would add a
// multiply and a modulo to every byte of every tag; a binary search would add
// unpredictable branches. Names are case-sensitive ASCII: USFX is XML, and XML
// names are case-sensitive.
//
// The inverse tables are indexed by enum id for diagnostics and tests. Every
// entry is written out (no arithmetic between ids and strings) so that a
// renumbering shows up as a compile-time-designated-initializer failure rather
// than as silently swapped names.
//
// SPDX-License-Identifier: MIT

#include "usfx.h"

#include <assert.h>
#include <stddef.h>
#include <string.h>

// Relate the name limits to the domain. "optionalLineBreak" is the longest
// element name; "link-title" is the longest attribute name. The xsi attribute
// set is exempt from the table and is matched by prefix in the parser.
_Static_assert(sizeof("optionalLineBreak") - 1 <= USFX_NAME_BYTES_MAX,
    "USFX_NAME_BYTES_MAX must fit the longest element name");
_Static_assert(sizeof("link-title") - 1 <= USFX_NAME_BYTES_MAX,
    "USFX_NAME_BYTES_MAX must fit the longest attribute name");
_Static_assert(USFX_ATTRS_MAX >= 8, "must fit the busiest element <w> with eight attributes");
_Static_assert(USFX_ELEMENT_COUNT == USFX_ELEMENT_ZCY + 1, "element ids must be consecutive");
_Static_assert(USFX_ATTRIBUTE_COUNT == USFX_ATTRIBUTE_X_MORPH + 1,
    "attribute ids must be consecutive");

// Match one candidate name only after its length agrees, so memcmp never reads
// past the caller's span. The literal length is compile-time, hence sizeof.
#define ELEMENT_MATCH(literal, identifier) \
    if (name_length == (uint32_t)(sizeof(literal) - 1)) { \
        if (memcmp(name_bytes, literal, sizeof(literal) - 1) == 0) { \
            return identifier; \
        } \
    }

#define ATTRIBUTE_MATCH(literal, identifier) ELEMENT_MATCH(literal, identifier)

static uint32_t element_lookup_a(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("add", USFX_ELEMENT_ADD);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_b(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("b", USFX_ELEMENT_B);
    ELEMENT_MATCH("bd", USFX_ELEMENT_BD);
    ELEMENT_MATCH("bdit", USFX_ELEMENT_BDIT);
    ELEMENT_MATCH("bk", USFX_ELEMENT_BK);
    ELEMENT_MATCH("book", USFX_ELEMENT_BOOK);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_c(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("c", USFX_ELEMENT_C);
    ELEMENT_MATCH("ca", USFX_ELEMENT_CA);
    ELEMENT_MATCH("caption", USFX_ELEMENT_CAPTION);
    ELEMENT_MATCH("catalog", USFX_ELEMENT_CATALOG);
    ELEMENT_MATCH("char", USFX_ELEMENT_CHAR);
    ELEMENT_MATCH("cl", USFX_ELEMENT_CL);
    ELEMENT_MATCH("copyright", USFX_ELEMENT_COPYRIGHT);
    ELEMENT_MATCH("cp", USFX_ELEMENT_CP);
    ELEMENT_MATCH("cs", USFX_ELEMENT_CS);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_d(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("d", USFX_ELEMENT_D);
    ELEMENT_MATCH("da", USFX_ELEMENT_DA);
    ELEMENT_MATCH("dc", USFX_ELEMENT_DC);
    ELEMENT_MATCH("description", USFX_ELEMENT_DESCRIPTION);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_e(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("ef", USFX_ELEMENT_EF);
    ELEMENT_MATCH("em", USFX_ELEMENT_EM);
    ELEMENT_MATCH("ex", USFX_ELEMENT_EX);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_f(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("f", USFX_ELEMENT_F);
    ELEMENT_MATCH("fdc", USFX_ELEMENT_FDC);
    ELEMENT_MATCH("fig", USFX_ELEMENT_FIG);
    ELEMENT_MATCH("fk", USFX_ELEMENT_FK);
    ELEMENT_MATCH("fl", USFX_ELEMENT_FL);
    ELEMENT_MATCH("fm", USFX_ELEMENT_FM);
    ELEMENT_MATCH("fp", USFX_ELEMENT_FP);
    ELEMENT_MATCH("fq", USFX_ELEMENT_FQ);
    ELEMENT_MATCH("fqa", USFX_ELEMENT_FQA);
    ELEMENT_MATCH("fr", USFX_ELEMENT_FR);
    ELEMENT_MATCH("fs", USFX_ELEMENT_FS);
    ELEMENT_MATCH("ft", USFX_ELEMENT_FT);
    ELEMENT_MATCH("fv", USFX_ELEMENT_FV);
    ELEMENT_MATCH("fw", USFX_ELEMENT_FW);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_g(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("generated", USFX_ELEMENT_GENERATED);
    ELEMENT_MATCH("gw", USFX_ELEMENT_GW);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_h(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("h", USFX_ELEMENT_H);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_i(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("id", USFX_ELEMENT_ID);
    ELEMENT_MATCH("ide", USFX_ELEMENT_IDE);
    ELEMENT_MATCH("ior", USFX_ELEMENT_IOR);
    ELEMENT_MATCH("it", USFX_ELEMENT_IT);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_j(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("jmp", USFX_ELEMENT_JMP);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_k(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("k", USFX_ELEMENT_K);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_l(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("languageCode", USFX_ELEMENT_LANGUAGECODE);
    ELEMENT_MATCH("location", USFX_ELEMENT_LOCATION);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_m(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("milestone", USFX_ELEMENT_MILESTONE);
    ELEMENT_MATCH("ms", USFX_ELEMENT_MS);
    ELEMENT_MATCH("mt", USFX_ELEMENT_MT);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_n(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("nd", USFX_ELEMENT_ND);
    ELEMENT_MATCH("ndx", USFX_ELEMENT_NDX);
    ELEMENT_MATCH("no", USFX_ELEMENT_NO);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_o(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("optionalLineBreak", USFX_ELEMENT_OPTIONALLINEBREAK);
    ELEMENT_MATCH("ord", USFX_ELEMENT_ORD);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_p(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("p", USFX_ELEMENT_P);
    ELEMENT_MATCH("para", USFX_ELEMENT_PARA);
    ELEMENT_MATCH("periph", USFX_ELEMENT_PERIPH);
    ELEMENT_MATCH("pn", USFX_ELEMENT_PN);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_q(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("q", USFX_ELEMENT_Q);
    ELEMENT_MATCH("qac", USFX_ELEMENT_QAC);
    ELEMENT_MATCH("qd", USFX_ELEMENT_QD);
    ELEMENT_MATCH("qs", USFX_ELEMENT_QS);
    ELEMENT_MATCH("qt", USFX_ELEMENT_QT);
    ELEMENT_MATCH("quoteEnd", USFX_ELEMENT_QUOTEEND);
    ELEMENT_MATCH("quoteRemind", USFX_ELEMENT_QUOTEREMIND);
    ELEMENT_MATCH("quoteStart", USFX_ELEMENT_QUOTESTART);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_r(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("rb", USFX_ELEMENT_RB);
    ELEMENT_MATCH("ref", USFX_ELEMENT_REF);
    ELEMENT_MATCH("reference", USFX_ELEMENT_REFERENCE);
    ELEMENT_MATCH("rem", USFX_ELEMENT_REM);
    ELEMENT_MATCH("rq", USFX_ELEMENT_RQ);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_s(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("s", USFX_ELEMENT_S);
    ELEMENT_MATCH("sc", USFX_ELEMENT_SC);
    ELEMENT_MATCH("sectionBoundary", USFX_ELEMENT_SECTIONBOUNDARY);
    ELEMENT_MATCH("sidebar", USFX_ELEMENT_SIDEBAR);
    ELEMENT_MATCH("sig", USFX_ELEMENT_SIG);
    ELEMENT_MATCH("size", USFX_ELEMENT_SIZE);
    ELEMENT_MATCH("sls", USFX_ELEMENT_SLS);
    ELEMENT_MATCH("sup", USFX_ELEMENT_SUP);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_t(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("table", USFX_ELEMENT_TABLE);
    ELEMENT_MATCH("tc", USFX_ELEMENT_TC);
    ELEMENT_MATCH("tcr", USFX_ELEMENT_TCR);
    ELEMENT_MATCH("th", USFX_ELEMENT_TH);
    ELEMENT_MATCH("thr", USFX_ELEMENT_THR);
    ELEMENT_MATCH("tl", USFX_ELEMENT_TL);
    ELEMENT_MATCH("toc", USFX_ELEMENT_TOC);
    ELEMENT_MATCH("toca", USFX_ELEMENT_TOCA);
    ELEMENT_MATCH("tr", USFX_ELEMENT_TR);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_u(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("usfm", USFX_ELEMENT_USFM);
    ELEMENT_MATCH("usfx", USFX_ELEMENT_USFX);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_v(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("v", USFX_ELEMENT_V);
    ELEMENT_MATCH("va", USFX_ELEMENT_VA);
    ELEMENT_MATCH("ve", USFX_ELEMENT_VE);
    ELEMENT_MATCH("vp", USFX_ELEMENT_VP);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_w(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("w", USFX_ELEMENT_W);
    ELEMENT_MATCH("wa", USFX_ELEMENT_WA);
    ELEMENT_MATCH("wg", USFX_ELEMENT_WG);
    ELEMENT_MATCH("wh", USFX_ELEMENT_WH);
    ELEMENT_MATCH("wj", USFX_ELEMENT_WJ);
    ELEMENT_MATCH("wr", USFX_ELEMENT_WR);
    ELEMENT_MATCH("wtp", USFX_ELEMENT_WTP);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_x(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("x", USFX_ELEMENT_X);
    ELEMENT_MATCH("xdc", USFX_ELEMENT_XDC);
    ELEMENT_MATCH("xk", USFX_ELEMENT_XK);
    ELEMENT_MATCH("xnt", USFX_ELEMENT_XNT);
    ELEMENT_MATCH("xo", USFX_ELEMENT_XO);
    ELEMENT_MATCH("xot", USFX_ELEMENT_XOT);
    ELEMENT_MATCH("xq", USFX_ELEMENT_XQ);
    ELEMENT_MATCH("xt", USFX_ELEMENT_XT);
    ELEMENT_MATCH("xta", USFX_ELEMENT_XTA);
    return USFX_ELEMENT_NONE;
}

static uint32_t element_lookup_z(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ELEMENT_MATCH("zcb", USFX_ELEMENT_ZCB);
    ELEMENT_MATCH("zcg", USFX_ELEMENT_ZCG);
    ELEMENT_MATCH("zcr", USFX_ELEMENT_ZCR);
    ELEMENT_MATCH("zcy", USFX_ELEMENT_ZCY);
    return USFX_ELEMENT_NONE;
}

// Dispatches once per name on the first byte. Unknown first bytes and
// non-vocabulary spellings fall through to NONE; the parser turns NONE
// into a precise UNKNOWN_ELEMENT with the caller's diagnostics.
uint32_t usfx_element_lookup(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length <= USFX_NAME_BYTES_MAX);
    if (name_length == 0) {
        return USFX_ELEMENT_NONE;
    }
    switch (name_bytes[0]) {
    case 'a':
        return element_lookup_a(name_bytes, name_length);
    case 'b':
        return element_lookup_b(name_bytes, name_length);
    case 'c':
        return element_lookup_c(name_bytes, name_length);
    case 'd':
        return element_lookup_d(name_bytes, name_length);
    case 'e':
        return element_lookup_e(name_bytes, name_length);
    case 'f':
        return element_lookup_f(name_bytes, name_length);
    case 'g':
        return element_lookup_g(name_bytes, name_length);
    case 'h':
        return element_lookup_h(name_bytes, name_length);
    case 'i':
        return element_lookup_i(name_bytes, name_length);
    case 'j':
        return element_lookup_j(name_bytes, name_length);
    case 'k':
        return element_lookup_k(name_bytes, name_length);
    case 'l':
        return element_lookup_l(name_bytes, name_length);
    case 'm':
        return element_lookup_m(name_bytes, name_length);
    case 'n':
        return element_lookup_n(name_bytes, name_length);
    case 'o':
        return element_lookup_o(name_bytes, name_length);
    case 'p':
        return element_lookup_p(name_bytes, name_length);
    case 'q':
        return element_lookup_q(name_bytes, name_length);
    case 'r':
        return element_lookup_r(name_bytes, name_length);
    case 's':
        return element_lookup_s(name_bytes, name_length);
    case 't':
        return element_lookup_t(name_bytes, name_length);
    case 'u':
        return element_lookup_u(name_bytes, name_length);
    case 'v':
        return element_lookup_v(name_bytes, name_length);
    case 'w':
        return element_lookup_w(name_bytes, name_length);
    case 'x':
        return element_lookup_x(name_bytes, name_length);
    case 'z':
        return element_lookup_z(name_bytes, name_length);
    default:
        return USFX_ELEMENT_NONE;
    }
}

static uint32_t attribute_lookup_a(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("attribute", USFX_ATTRIBUTE_ATTRIBUTE);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_b(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("bcv", USFX_ATTRIBUTE_BCV);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_c(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("caller", USFX_ATTRIBUTE_CALLER);
    ATTRIBUTE_MATCH("charset", USFX_ATTRIBUTE_CHARSET);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_g(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("gloss", USFX_ATTRIBUTE_GLOSS);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_i(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("id", USFX_ATTRIBUTE_ID);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_l(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("l", USFX_ATTRIBUTE_L);
    ATTRIBUTE_MATCH("lemma", USFX_ATTRIBUTE_LEMMA);
    ATTRIBUTE_MATCH("level", USFX_ATTRIBUTE_LEVEL);
    ATTRIBUTE_MATCH("link-href", USFX_ATTRIBUTE_LINK_HREF);
    ATTRIBUTE_MATCH("link-id", USFX_ATTRIBUTE_LINK_ID);
    ATTRIBUTE_MATCH("link-title", USFX_ATTRIBUTE_LINK_TITLE);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_m(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("m", USFX_ATTRIBUTE_M);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_p(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("plural", USFX_ATTRIBUTE_PLURAL);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_r(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("root", USFX_ATTRIBUTE_ROOT);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_s(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("s", USFX_ATTRIBUTE_S);
    ATTRIBUTE_MATCH("sfm", USFX_ATTRIBUTE_SFM);
    ATTRIBUTE_MATCH("src", USFX_ATTRIBUTE_SRC);
    ATTRIBUTE_MATCH("srcloc", USFX_ATTRIBUTE_SRCLOC);
    ATTRIBUTE_MATCH("strong", USFX_ATTRIBUTE_STRONG);
    ATTRIBUTE_MATCH("style", USFX_ATTRIBUTE_STYLE);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_t(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("tgt", USFX_ATTRIBUTE_TGT);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_v(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("vp", USFX_ATTRIBUTE_VP);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_w(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("web", USFX_ATTRIBUTE_WEB);
    ATTRIBUTE_MATCH("who", USFX_ATTRIBUTE_WHO);
    return USFX_ATTRIBUTE_NONE;
}

static uint32_t attribute_lookup_x(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length > 0);
    ATTRIBUTE_MATCH("x-morph", USFX_ATTRIBUTE_X_MORPH);
    return USFX_ATTRIBUTE_NONE;
}

// Attribute names include hyphens (link-id, x-morph). A hyphen is just a
// byte to the switch, so the same first-byte dispatch applies.
uint32_t usfx_attribute_lookup(const char *name_bytes, uint32_t name_length)
{
    assert(name_bytes != NULL);
    assert(name_length <= USFX_NAME_BYTES_MAX);
    if (name_length == 0) {
        return USFX_ATTRIBUTE_NONE;
    }
    switch (name_bytes[0]) {
    case 'a':
        return attribute_lookup_a(name_bytes, name_length);
    case 'b':
        return attribute_lookup_b(name_bytes, name_length);
    case 'c':
        return attribute_lookup_c(name_bytes, name_length);
    case 'g':
        return attribute_lookup_g(name_bytes, name_length);
    case 'i':
        return attribute_lookup_i(name_bytes, name_length);
    case 'l':
        return attribute_lookup_l(name_bytes, name_length);
    case 'm':
        return attribute_lookup_m(name_bytes, name_length);
    case 'p':
        return attribute_lookup_p(name_bytes, name_length);
    case 'r':
        return attribute_lookup_r(name_bytes, name_length);
    case 's':
        return attribute_lookup_s(name_bytes, name_length);
    case 't':
        return attribute_lookup_t(name_bytes, name_length);
    case 'v':
        return attribute_lookup_v(name_bytes, name_length);
    case 'w':
        return attribute_lookup_w(name_bytes, name_length);
    case 'x':
        return attribute_lookup_x(name_bytes, name_length);
    default:
        return USFX_ATTRIBUTE_NONE;
    }
}

// Inverse maps. NONE is "null" so a zeroed or NONE id reads as such in a
// diagnostic instead of masquerading as a real element named "".
static const char *const element_names[USFX_ELEMENT_COUNT] = {
    [USFX_ELEMENT_NONE] = "null",
    [USFX_ELEMENT_ADD] = "add",
    [USFX_ELEMENT_B] = "b",
    [USFX_ELEMENT_BD] = "bd",
    [USFX_ELEMENT_BDIT] = "bdit",
    [USFX_ELEMENT_BK] = "bk",
    [USFX_ELEMENT_BOOK] = "book",
    [USFX_ELEMENT_C] = "c",
    [USFX_ELEMENT_CA] = "ca",
    [USFX_ELEMENT_CAPTION] = "caption",
    [USFX_ELEMENT_CATALOG] = "catalog",
    [USFX_ELEMENT_CHAR] = "char",
    [USFX_ELEMENT_CL] = "cl",
    [USFX_ELEMENT_COPYRIGHT] = "copyright",
    [USFX_ELEMENT_CP] = "cp",
    [USFX_ELEMENT_CS] = "cs",
    [USFX_ELEMENT_D] = "d",
    [USFX_ELEMENT_DA] = "da",
    [USFX_ELEMENT_DC] = "dc",
    [USFX_ELEMENT_DESCRIPTION] = "description",
    [USFX_ELEMENT_EF] = "ef",
    [USFX_ELEMENT_EM] = "em",
    [USFX_ELEMENT_EX] = "ex",
    [USFX_ELEMENT_F] = "f",
    [USFX_ELEMENT_FDC] = "fdc",
    [USFX_ELEMENT_FIG] = "fig",
    [USFX_ELEMENT_FK] = "fk",
    [USFX_ELEMENT_FL] = "fl",
    [USFX_ELEMENT_FM] = "fm",
    [USFX_ELEMENT_FP] = "fp",
    [USFX_ELEMENT_FQ] = "fq",
    [USFX_ELEMENT_FQA] = "fqa",
    [USFX_ELEMENT_FR] = "fr",
    [USFX_ELEMENT_FS] = "fs",
    [USFX_ELEMENT_FT] = "ft",
    [USFX_ELEMENT_FV] = "fv",
    [USFX_ELEMENT_FW] = "fw",
    [USFX_ELEMENT_GENERATED] = "generated",
    [USFX_ELEMENT_GW] = "gw",
    [USFX_ELEMENT_H] = "h",
    [USFX_ELEMENT_ID] = "id",
    [USFX_ELEMENT_IDE] = "ide",
    [USFX_ELEMENT_IOR] = "ior",
    [USFX_ELEMENT_IT] = "it",
    [USFX_ELEMENT_JMP] = "jmp",
    [USFX_ELEMENT_K] = "k",
    [USFX_ELEMENT_LANGUAGECODE] = "languageCode",
    [USFX_ELEMENT_LOCATION] = "location",
    [USFX_ELEMENT_MILESTONE] = "milestone",
    [USFX_ELEMENT_MS] = "ms",
    [USFX_ELEMENT_MT] = "mt",
    [USFX_ELEMENT_ND] = "nd",
    [USFX_ELEMENT_NDX] = "ndx",
    [USFX_ELEMENT_NO] = "no",
    [USFX_ELEMENT_OPTIONALLINEBREAK] = "optionalLineBreak",
    [USFX_ELEMENT_ORD] = "ord",
    [USFX_ELEMENT_P] = "p",
    [USFX_ELEMENT_PARA] = "para",
    [USFX_ELEMENT_PERIPH] = "periph",
    [USFX_ELEMENT_PN] = "pn",
    [USFX_ELEMENT_Q] = "q",
    [USFX_ELEMENT_QAC] = "qac",
    [USFX_ELEMENT_QD] = "qd",
    [USFX_ELEMENT_QS] = "qs",
    [USFX_ELEMENT_QT] = "qt",
    [USFX_ELEMENT_QUOTEEND] = "quoteEnd",
    [USFX_ELEMENT_QUOTEREMIND] = "quoteRemind",
    [USFX_ELEMENT_QUOTESTART] = "quoteStart",
    [USFX_ELEMENT_RB] = "rb",
    [USFX_ELEMENT_REF] = "ref",
    [USFX_ELEMENT_REFERENCE] = "reference",
    [USFX_ELEMENT_REM] = "rem",
    [USFX_ELEMENT_RQ] = "rq",
    [USFX_ELEMENT_S] = "s",
    [USFX_ELEMENT_SC] = "sc",
    [USFX_ELEMENT_SECTIONBOUNDARY] = "sectionBoundary",
    [USFX_ELEMENT_SIDEBAR] = "sidebar",
    [USFX_ELEMENT_SIG] = "sig",
    [USFX_ELEMENT_SIZE] = "size",
    [USFX_ELEMENT_SLS] = "sls",
    [USFX_ELEMENT_SUP] = "sup",
    [USFX_ELEMENT_TABLE] = "table",
    [USFX_ELEMENT_TC] = "tc",
    [USFX_ELEMENT_TCR] = "tcr",
    [USFX_ELEMENT_TH] = "th",
    [USFX_ELEMENT_THR] = "thr",
    [USFX_ELEMENT_TL] = "tl",
    [USFX_ELEMENT_TOC] = "toc",
    [USFX_ELEMENT_TOCA] = "toca",
    [USFX_ELEMENT_TR] = "tr",
    [USFX_ELEMENT_USFM] = "usfm",
    [USFX_ELEMENT_USFX] = "usfx",
    [USFX_ELEMENT_V] = "v",
    [USFX_ELEMENT_VA] = "va",
    [USFX_ELEMENT_VE] = "ve",
    [USFX_ELEMENT_VP] = "vp",
    [USFX_ELEMENT_W] = "w",
    [USFX_ELEMENT_WA] = "wa",
    [USFX_ELEMENT_WG] = "wg",
    [USFX_ELEMENT_WH] = "wh",
    [USFX_ELEMENT_WJ] = "wj",
    [USFX_ELEMENT_WR] = "wr",
    [USFX_ELEMENT_WTP] = "wtp",
    [USFX_ELEMENT_X] = "x",
    [USFX_ELEMENT_XDC] = "xdc",
    [USFX_ELEMENT_XK] = "xk",
    [USFX_ELEMENT_XNT] = "xnt",
    [USFX_ELEMENT_XO] = "xo",
    [USFX_ELEMENT_XOT] = "xot",
    [USFX_ELEMENT_XQ] = "xq",
    [USFX_ELEMENT_XT] = "xt",
    [USFX_ELEMENT_XTA] = "xta",
    [USFX_ELEMENT_ZCB] = "zcb",
    [USFX_ELEMENT_ZCG] = "zcg",
    [USFX_ELEMENT_ZCR] = "zcr",
    [USFX_ELEMENT_ZCY] = "zcy",
};

_Static_assert(sizeof(element_names) / sizeof(element_names[0]) == USFX_ELEMENT_COUNT,
    "element name table must cover every id");

static const char *const attribute_names[USFX_ATTRIBUTE_COUNT] = {
    [USFX_ATTRIBUTE_NONE] = "null",
    [USFX_ATTRIBUTE_ATTRIBUTE] = "attribute",
    [USFX_ATTRIBUTE_BCV] = "bcv",
    [USFX_ATTRIBUTE_CALLER] = "caller",
    [USFX_ATTRIBUTE_CHARSET] = "charset",
    [USFX_ATTRIBUTE_GLOSS] = "gloss",
    [USFX_ATTRIBUTE_ID] = "id",
    [USFX_ATTRIBUTE_L] = "l",
    [USFX_ATTRIBUTE_LEMMA] = "lemma",
    [USFX_ATTRIBUTE_LEVEL] = "level",
    [USFX_ATTRIBUTE_LINK_HREF] = "link-href",
    [USFX_ATTRIBUTE_LINK_ID] = "link-id",
    [USFX_ATTRIBUTE_LINK_TITLE] = "link-title",
    [USFX_ATTRIBUTE_M] = "m",
    [USFX_ATTRIBUTE_PLURAL] = "plural",
    [USFX_ATTRIBUTE_ROOT] = "root",
    [USFX_ATTRIBUTE_S] = "s",
    [USFX_ATTRIBUTE_SFM] = "sfm",
    [USFX_ATTRIBUTE_SRC] = "src",
    [USFX_ATTRIBUTE_SRCLOC] = "srcloc",
    [USFX_ATTRIBUTE_STRONG] = "strong",
    [USFX_ATTRIBUTE_STYLE] = "style",
    [USFX_ATTRIBUTE_TGT] = "tgt",
    [USFX_ATTRIBUTE_VP] = "vp",
    [USFX_ATTRIBUTE_WEB] = "web",
    [USFX_ATTRIBUTE_WHO] = "who",
    [USFX_ATTRIBUTE_X_MORPH] = "x-morph",
};

_Static_assert(sizeof(attribute_names) / sizeof(attribute_names[0]) == USFX_ATTRIBUTE_COUNT,
    "attribute name table must cover every id");

// Out-of-range ids are a data question, not a programming error: diagnostics
// and tests may hold a stale id after a schema change, and returning "?" beats
// crashing while reporting an error.
const char *usfx_element_name(uint32_t element)
{
    assert(element_names[USFX_ELEMENT_NONE] != NULL);
    assert(sizeof(element_names) / sizeof(element_names[0]) == USFX_ELEMENT_COUNT);
    if (element < USFX_ELEMENT_COUNT) {
        const char *name_bytes = element_names[element];
        assert(name_bytes != NULL);
        return name_bytes;
    }
    return "?";
}

const char *usfx_attribute_name(uint32_t attribute)
{
    assert(attribute_names[USFX_ATTRIBUTE_NONE] != NULL);
    assert(sizeof(attribute_names) / sizeof(attribute_names[0]) == USFX_ATTRIBUTE_COUNT);
    if (attribute < USFX_ATTRIBUTE_COUNT) {
        const char *name_bytes = attribute_names[attribute];
        assert(name_bytes != NULL);
        return name_bytes;
    }
    return "?";
}
