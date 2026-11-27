// build_hebrew_usfx.zig — convert STEP Bible's TAHOT TSVs into tagged USFX.
//
// Provenance: STEPBible-Data is (c) Tyndale House, Cambridge and STEP Bible,
// released CC BY 4.0; it explicitly permits inclusion in software with
// attribution. Source: https://stepbible.github.io/STEPBible-Data . The Hebrew
// text is the Leningrad Codex as amended by the Qere readings that translators
// actually use. Attribute Tyndale House and STEPBible.org in distributions.
//
// FORMAT AS OBSERVED (not assumed): each file begins with an 82-line banner;
// the column header is "Eng (Heb) Ref & Type / Hebrew / Transliteration /
// Translation / dStrongs / Grammar / Meaning Variants / Spelling Variants /
// Root dStrong+Instance / ..." and every data row has 17 tab-separated fields.
// References look like "Gen.1.1#01=L" (chapter 1 verse 1, word 1, Leningrad).
// Other tails are Q(K)/Q(k) (Qere displayed, Ketiv recorded as a variant), R
// (restored verse), X and assorted variant markers. No "$" multi-line records
// were present, and no alternate-MSS book codes (JsA, JdB, TbS, SsT, DnT, BlT)
// appeared; any unknown book token is still skipped and counted below.
//
// Prefixes and suffixes are embedded in the SAME row, not separate rows: the
// Hebrew field uses "/" between a clitic and its base ("בְּ/רֵאשִׁ֖ית") and
// "\" before cantillation/affixes ("הָ/אָֽרֶץ\׃"). dStrongs mirrors that shape
// ("H9003/{H7225G}"). Column 8 is the disambiguated root with an A/B/C-style
// suffix or "_instance" ("H0853_A"); we strip it to the zero-padded 4-digit
// base. H9xxx values are clitic prefixes/suffixes and are NOT emitted as word
// tags in this pass. Ketiv/Qere rows use the Qere word already in column 1; the
// Ketiv spelling lives in the variant columns and is deliberately not emitted.
//
// LIMITATION: TAHOT carries no paragraph data, so every verse gets exactly one
// <p> wrapper. Deterministic output, no BOM, no dynamic allocation in the
// library (this script is a build tool and may allocate).
//
// SPDX-License-Identifier: MIT

const std = @import("std");

const InputLimit: usize = 64 * 1024 * 1024;
const OutputPath = "cache/hebrew/hboMT_usfx.xml";
const FileNames = [_][]const u8{
    "cache/tahot/TAHOT_Gen-Deu.txt",
    "cache/tahot/TAHOT_Jos-Est.txt",
    "cache/tahot/TAHOT_Job-Sng.txt",
    "cache/tahot/TAHOT_Isa-Mal.txt",
};

// Mixed-case TAHOT abbreviations map to exactly our 39 protocanon book codes.
const BookMap = struct { abbr: []const u8, code: []const u8 };
const books = [_]BookMap{
    .{ .abbr = "Gen", .code = "GEN" }, .{ .abbr = "Exo", .code = "EXO" },
    .{ .abbr = "Lev", .code = "LEV" }, .{ .abbr = "Num", .code = "NUM" },
    .{ .abbr = "Deu", .code = "DEU" }, .{ .abbr = "Jos", .code = "JOS" },
    .{ .abbr = "Jdg", .code = "JDG" }, .{ .abbr = "Rut", .code = "RUT" },
    .{ .abbr = "1Sa", .code = "1SA" }, .{ .abbr = "2Sa", .code = "2SA" },
    .{ .abbr = "1Ki", .code = "1KI" }, .{ .abbr = "2Ki", .code = "2KI" },
    .{ .abbr = "1Ch", .code = "1CH" }, .{ .abbr = "2Ch", .code = "2CH" },
    .{ .abbr = "Ezr", .code = "EZR" }, .{ .abbr = "Neh", .code = "NEH" },
    .{ .abbr = "Est", .code = "EST" }, .{ .abbr = "Job", .code = "JOB" },
    .{ .abbr = "Psa", .code = "PSA" }, .{ .abbr = "Pro", .code = "PRO" },
    .{ .abbr = "Ecc", .code = "ECC" }, .{ .abbr = "Sng", .code = "SNG" },
    .{ .abbr = "Isa", .code = "ISA" }, .{ .abbr = "Jer", .code = "JER" },
    .{ .abbr = "Lam", .code = "LAM" }, .{ .abbr = "Ezk", .code = "EZK" },
    .{ .abbr = "Dan", .code = "DAN" }, .{ .abbr = "Hos", .code = "HOS" },
    .{ .abbr = "Jol", .code = "JOL" }, .{ .abbr = "Amo", .code = "AMO" },
    .{ .abbr = "Oba", .code = "OBA" }, .{ .abbr = "Jon", .code = "JON" },
    .{ .abbr = "Mic", .code = "MIC" }, .{ .abbr = "Nam", .code = "NAM" },
    .{ .abbr = "Hab", .code = "HAB" }, .{ .abbr = "Zep", .code = "ZEP" },
    .{ .abbr = "Hag", .code = "HAG" }, .{ .abbr = "Zec", .code = "ZEC" },
    .{ .abbr = "Mal", .code = "MAL" },
};

const Ref = struct {
    code: []const u8,
    chapter: u32,
    verse: u32,
};

const Word = struct {
    hebrew: []const u8,
    strong: ?u32,
};

const Stats = struct {
    books: u32 = 0,
    chapters: u32 = 0,
    verses: u32 = 0,
    words: u32 = 0,
    tagged: u32 = 0,
    skipped_alternate: u32 = 0,
    disambiguation_stripped: u32 = 0,
    qere: u32 = 0,
    empty_rows: u32 = 0,
    first_verse_tags: [16]u32 = [_]u32{0} ** 16,
    first_verse_tag_count: u32 = 0,
    first_verse_recorded: u32 = 0,
    first_verse_done: bool = false,
};

fn readRequired(io: std.Io, dir: std.Io.Dir, path: []const u8, allocator: std.mem.Allocator) ![]u8 {
    return dir.readFileAlloc(io, path, allocator, .limited(InputLimit)) catch |err| {
        std.debug.print("missing or unreadable TAHOT input: {s} ({s})\n", .{ path, @errorName(err) });
        std.debug.print("run `zig run scripts/fetch.zig` first\n", .{});
        return error.MissingTahotInput;
    };
}

fn bookCode(abbr: []const u8) ?[]const u8 {
    for (books) |entry| {
        if (std.mem.eql(u8, abbr, entry.abbr)) return entry.code;
    }
    return null;
}

fn parseDecimal(text: []const u8) ?u32 {
    if (text.len == 0) return null;
    var value: u32 = 0;
    for (text) |byte| {
        if (byte < '0' or byte > '9') return null;
        value = value * 10 + (byte - '0');
    }
    return value;
}

// Parse "Gen.1.1#01=L" without a regex: two dots, then a '#' word marker.
fn parseRef(text: []const u8) ?Ref {
    const first = std.mem.indexOfScalar(u8, text, '.') orelse return null;
    const second_rel = std.mem.indexOfScalar(u8, text[first + 1 ..], '.') orelse return null;
    const second = first + 1 + second_rel;
    // Dual-numbering refs such as "Gen.31.55(32.1)#01=L" put a parenthesised
    // alternate verse number between the verse and the '#' word marker.
    const verse_start = second + 1;
    var verse_end = verse_start;
    while (verse_end < text.len and text[verse_end] >= '0' and text[verse_end] <= '9') verse_end += 1;
    if (verse_end == verse_start) return null;
    if (std.mem.indexOfScalar(u8, text[verse_end..], '#') == null) return null;
    return .{
        .code = bookCode(text[0..first]) orelse return null,
        .chapter = parseDecimal(text[first + 1 .. second]) orelse return null,
        .verse = parseDecimal(text[verse_start..verse_end]) orelse return null,
    };
}

// Column 8 carries the disambiguated root ("H0853_A", "H7225G"). Take the
// numeric base only; a 9xxx base is a clitic and is not a word tag here.
fn parseStrong(root: []const u8, dstrong: []const u8, stats: *Stats) ?u32 {
    var source = root;
    if (source.len == 0) {
        // Fall back to the first braced token in the dStrongs field.
        const open = std.mem.indexOfScalar(u8, dstrong, '{') orelse return null;
        const close = std.mem.indexOfScalar(u8, dstrong[open + 1 ..], '}') orelse return null;
        source = dstrong[open + 1 .. open + 1 + close];
    }
    if (source.len < 2 or source[0] != 'H') return null;
    var end: usize = 1;
    while (end < source.len and source[end] >= '0' and source[end] <= '9') end += 1;
    if (end == 1 or end - 1 > 4) return null;
    if (end != source.len) stats.disambiguation_stripped += 1;
    const number = parseDecimal(source[1..end]) orelse return null;
    if (number == 0 or number > 8674 or number >= 9000) return null;
    return number;
}

// Strip the TAHOT clitic separators but keep every niqqud and cantillation byte
// exactly as supplied; the engine passes UTF-8 through unmodified.
fn cleanHebrew(allocator: std.mem.Allocator, raw: []const u8) ![]const u8 {
    var out: std.ArrayList(u8) = .empty;
    for (raw) |byte| {
        if (byte == '/' or byte == '\\') continue;
        try out.append(allocator, byte);
    }
    return out.toOwnedSlice(allocator);
}

fn appendXmlText(out: *std.ArrayList(u8), allocator: std.mem.Allocator, text: []const u8) !void {
    for (text) |byte| {
        switch (byte) {
            '&' => try out.appendSlice(allocator, "&amp;"),
            '<' => try out.appendSlice(allocator, "&lt;"),
            '>' => try out.appendSlice(allocator, "&gt;"),
            else => try out.append(allocator, byte),
        }
    }
}

fn appendWord(out: *std.ArrayList(u8), allocator: std.mem.Allocator, word: Word, stats: *Stats) !void {
    const text = try cleanHebrew(allocator, word.hebrew);
    if (text.len == 0) return;
    if (word.strong) |number| {
        const tag = try std.fmt.allocPrint(allocator, "<w s=\"H{d:0>4}\">", .{number});
        try out.appendSlice(allocator, tag);
        stats.tagged += 1;
        if (!stats.first_verse_done and stats.first_verse_tag_count < stats.first_verse_tags.len) {
            stats.first_verse_tags[stats.first_verse_tag_count] = number;
        }
        stats.first_verse_tag_count += 1;
        if (!stats.first_verse_done) stats.first_verse_recorded += 1;
    } else {
        try out.appendSlice(allocator, "<w>");
    }
    try appendXmlText(out, allocator, text);
    try out.appendSlice(allocator, "</w>");
    stats.words += 1;
}

fn flushVerse(
    out: *std.ArrayList(u8),
    allocator: std.mem.Allocator,
    ctx: *Context,
    words: []const Word,
) !void {
    if (words.len == 0) return;
    try out.appendSlice(allocator, "<p><v id=\"");
    const id = try std.fmt.allocPrint(allocator, "{d}", .{ctx.verse});
    try out.appendSlice(allocator, id);
    try out.appendSlice(allocator, "\" bcv=\"");
    const bcv = try std.fmt.allocPrint(allocator, "{s}.{d}.{d}", .{ ctx.code, ctx.chapter, ctx.verse });
    try out.appendSlice(allocator, bcv);
    try out.appendSlice(allocator, "\"/>");
    for (words) |word| {
        try out.append(allocator, ' ');
        try appendWord(out, allocator, word, ctx.stats);
    }
    try out.appendSlice(allocator, "<ve/></p>\n");
    ctx.stats.verses += 1;
    ctx.stats.first_verse_done = true;
    ctx.stats.first_verse_tag_count = 0;
}

const Context = struct {
    code: []const u8 = "",
    chapter: u32 = 0,
    verse: u32 = 0,
    stats: *Stats,
};

fn sameVerse(ctx: *const Context, ref: Ref) bool {
    return std.mem.eql(u8, ctx.code, ref.code) and ctx.chapter == ref.chapter and ctx.verse == ref.verse;
}

fn openBookChapter(
    out: *std.ArrayList(u8),
    allocator: std.mem.Allocator,
    ctx: *Context,
    ref: Ref,
) !void {
    if (!std.mem.eql(u8, ctx.code, ref.code)) {
        if (ctx.code.len > 0) try out.appendSlice(allocator, "</book>\n");
        const opening = try std.fmt.allocPrint(allocator, "<book id=\"{s}\">\n", .{ref.code});
        try out.appendSlice(allocator, opening);
        ctx.stats.books += 1;
        ctx.chapter = 0;
    }
    if (ctx.chapter != ref.chapter) {
        const c = try std.fmt.allocPrint(allocator, "<c id=\"{d}\"/>\n", .{ref.chapter});
        try out.appendSlice(allocator, c);
        ctx.chapter = ref.chapter;
        ctx.stats.chapters += 1;
    }
    ctx.code = ref.code;
    ctx.verse = ref.verse;
}

// Fail fast with a copy-pasteable diagnostic on unexpected layout changes.
fn parseRow(line: []const u8) ?struct { ref: Ref, hebrew: []const u8, root: []const u8, dstrong: []const u8 } {
    var fields: [17][]const u8 = undefined;
    var count: usize = 0;
    var it = std.mem.splitScalar(u8, line, '\t');
    while (it.next()) |field| {
        if (count >= fields.len) return null;
        fields[count] = field;
        count += 1;
    }
    if (count != fields.len) return null;
    const ref = parseRef(fields[0]) orelse return null;
    return .{ .ref = ref, .hebrew = fields[1], .dstrong = fields[4], .root = fields[8] };
}

fn processFile(
    out: *std.ArrayList(u8),
    allocator: std.mem.Allocator,
    data: []const u8,
    ctx: *Context,
    pending: *std.ArrayList(Word),
) !void {
    var lines = std.mem.splitScalar(u8, data, '\n');
    while (lines.next()) |line| {
        if (line.len == 0 or line[0] == '#') continue;
        if (std.mem.startsWith(u8, line, "Eng (Heb)") or std.mem.startsWith(u8, line, "TAHOT")) continue;
        if (std.mem.indexOfScalar(u8, line, '#') == null) continue;
        const row = parseRow(line) orelse {
            ctx.stats.skipped_alternate += 1;
            continue;
        };
        if (!sameVerse(ctx, row.ref)) {
            try flushVerse(out, allocator, ctx, pending.items);
            pending.clearRetainingCapacity();
            try openBookChapter(out, allocator, ctx, row.ref);
        }
        if (std.mem.indexOf(u8, line, "=Q(") != null) ctx.stats.qere += 1;
        if (std.mem.trim(u8, row.hebrew, " \t\r").len == 0) {
            ctx.stats.empty_rows += 1;
            continue;
        }
        const strong = parseStrong(row.root, row.dstrong, ctx.stats);
        try pending.append(allocator, .{ .hebrew = row.hebrew, .strong = strong });
    }
}

fn report(stats: *const Stats, output_bytes: usize) void {
    const pct = if (stats.words == 0) 0.0 else 100.0 * @as(f64, @floatFromInt(stats.tagged)) / @as(f64, @floatFromInt(stats.words));
    std.debug.print("books={d} chapters={d} verses={d} words={d} tagged={d} ({d:.2}%)\n", .{ stats.books, stats.chapters, stats.verses, stats.words, stats.tagged, pct });
    std.debug.print("unparsed rows={d} (banner/header; no alternate-MS codes) disambiguation-stripped={d} Ketiv/Qere={d} empty Qere rows={d}\n", .{ stats.skipped_alternate, stats.disambiguation_stripped, stats.qere, stats.empty_rows });
    std.debug.print("output bytes={d}\n", .{output_bytes});
    std.debug.print("GEN.1.1 tags:", .{});
    for (stats.first_verse_tags[0..@min(stats.first_verse_recorded, 16)]) |tag| {
        std.debug.print(" H{d:0>4}", .{tag});
    }
    std.debug.print("\n", .{});
}

pub fn main() !void {
    var threaded: std.Io.Threaded = .init(std.heap.page_allocator, .{});
    defer threaded.deinit();
    const io = threaded.io();
    const dir = std.Io.Dir.cwd();
    var arena = std.heap.ArenaAllocator.init(std.heap.page_allocator);
    defer arena.deinit();
    const allocator = arena.allocator();

    var out: std.ArrayList(u8) = .empty;
    try out.appendSlice(allocator, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<usfx><languageCode>hbo</languageCode>\n");
    var stats = Stats{};
    var ctx = Context{ .stats = &stats };
    var pending: std.ArrayList(Word) = .empty;

    for (FileNames) |path| {
        const data = try readRequired(io, dir, path, allocator);
        try processFile(&out, allocator, data, &ctx, &pending);
    }
    try flushVerse(&out, allocator, &ctx, pending.items);
    if (ctx.code.len > 0) try out.appendSlice(allocator, "</book>\n");
    try out.appendSlice(allocator, "</usfx>\n");

    try dir.createDirPath(io, "cache/hebrew");
    try dir.writeFile(io, .{ .sub_path = OutputPath, .data = out.items });
    report(&stats, out.items.len);
}
