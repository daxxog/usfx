// build_lexicon.zig — build the offline Strong's/BDB/Abbott-Smith blob.
//
// Provenance: Strong's dictionaries (1890/1894), BDB (1906), and Abbott-Smith
// (1922/1923) are public domain. CrossWire supplies the Sword packaging. The
// OpenScriptures OSIS files are used only as a differential witness and are
// never copied into the blob.
//
// The Sword layouts are documented in docs/lexicon.md. This script intentionally
// parses the real module bytes rather than relying on a library: zLD stores a
// key table in .dat, an 8-byte sorted index in .idx, and zlib blocks indexed by
// .zdx/.zdt. RawLD stores a 6-byte offset/size index with inline key lines.
//
// SPDX-License-Identifier: MIT

const std = @import("std");

const Span = struct {
    offset: u32 = 0,
    length: u32 = 0,
};

const ZEntry = struct {
    key: []const u8,
    text: []const u8,
};

const Block = struct {
    data: []u8,
    spans: []Span,
};

const Record = struct {
    key: []const u8,
    block: u32,
    index: u32,
};

const HebrewCount: u32 = 8674;
const GreekCount: u32 = 5624;
const HeaderBytes: u32 = 96;
const TableBytes: u32 = (HebrewCount * 2 + GreekCount * 2) * 8;
const PoolOffset: u32 = HeaderBytes + TableBytes;
const InputLimit: usize = 64 * 1024 * 1024;

const GreekPath = "cache/lexicon/StrongsGreek/modules/lexdict/zld/strongsgreek/dict";
const HebrewPath = "cache/lexicon/StrongsHebrew/modules/lexdict/rawld/strongshebrew/strongshebrew";
const AbbottPath = "cache/lexicon/AbbottSmith/modules/lexdict/zld/abbottsmith/dict";
const BdbPath = "cache/lexicon/BDBGlosses_Strongs/modules/lexdict/zld/bdbglosses_strongs/bdbglosses_strongs";
const OsisGreekPath = "cache/lexicon/osis-greek.xml";
const OsisHebrewPath = "cache/lexicon/osis-hebrew.xml";
const BlobPath = "cache/lexicon/lexicon.bin";
const DiffPath = "cache/lexicon/differences.txt";

fn readU32(bytes: []const u8, offset: usize) u32 {
    return @as(u32, bytes[offset]) | (@as(u32, bytes[offset + 1]) << 8) | (@as(u32, bytes[offset + 2]) << 16) | (@as(u32, bytes[offset + 3]) << 24);
}

fn readU16(bytes: []const u8, offset: usize) u16 {
    return @as(u16, bytes[offset]) | (@as(u16, bytes[offset + 1]) << 8);
}

fn putU32(bytes: []u8, offset: usize, value: u32) void {
    bytes[offset] = @truncate(value);
    bytes[offset + 1] = @truncate(value >> 8);
    bytes[offset + 2] = @truncate(value >> 16);
    bytes[offset + 3] = @truncate(value >> 24);
}

fn readRequired(
    io: std.Io,
    dir: std.Io.Dir,
    path: []const u8,
    allocator: std.mem.Allocator,
) ![]u8 {
    return dir.readFileAlloc(io, path, allocator, .limited(InputLimit)) catch |err| {
        std.debug.print("missing or unreadable lexicon input: {s} ({s})\n", .{ path, @errorName(err) });
        std.debug.print("run `zig run scripts/fetch.zig` first\n", .{});
        return error.MissingLexiconInput;
    };
}

fn inflate(allocator: std.mem.Allocator, compressed: []const u8) ![]u8 {
    var reader: std.Io.Reader = .fixed(compressed);
    var window: [std.compress.flate.max_window_len]u8 = undefined;
    var decompress = std.compress.flate.Decompress.init(&reader, .zlib, &window);
    return decompress.reader.allocRemaining(allocator, .unlimited);
}

fn loadZld(io: std.Io, dir: std.Io.Dir, allocator: std.mem.Allocator, base: []const u8) ![]ZEntry {
    const dat_path = try std.fmt.allocPrint(allocator, "{s}.dat", .{base});
    const idx_path = try std.fmt.allocPrint(allocator, "{s}.zdx", .{base});
    const zdt_path = try std.fmt.allocPrint(allocator, "{s}.zdt", .{base});
    const dat = try readRequired(io, dir, dat_path, allocator);
    const zdx = try readRequired(io, dir, idx_path, allocator);
    const zdt = try readRequired(io, dir, zdt_path, allocator);
    if (zdx.len % 8 != 0) return error.BadZldIndex;

    const block_count = zdx.len / 8;
    const blocks = try allocator.alloc(Block, block_count);
    for (blocks, 0..) |*block, index| {
        const offset = readU32(zdx, index * 8);
        const compressed_length = readU32(zdx, index * 8 + 4);
        if (offset > zdt.len or compressed_length > zdt.len - offset) {
            return error.BadZldBlock;
        }
        const data = try inflate(allocator, zdt[offset .. offset + compressed_length]);
        if (data.len < 4) return error.BadZldBlock;
        const count = readU32(data, 0);
        if (count > (data.len - 4) / 8) return error.BadZldBlock;
        const spans = try allocator.alloc(Span, count);
        for (spans, 0..) |*span, entry_index| {
            span.offset = readU32(data, 4 + entry_index * 8);
            span.length = readU32(data, 4 + entry_index * 8 + 4);
            if (span.offset > data.len or span.length > data.len - span.offset) {
                return error.BadZldBlock;
            }
        }
        block.* = .{ .data = data, .spans = spans };
    }

    var records: std.ArrayList(Record) = .empty;
    var position: usize = 0;
    while (position < dat.len) {
        const key_end = std.mem.indexOf(u8, dat[position..], "\r\n") orelse
            return error.BadZldData;
        const absolute_end = position + key_end;
        if (absolute_end + 12 > dat.len) return error.BadZldData;
        if (!std.mem.eql(u8, dat[absolute_end + 10 .. absolute_end + 12], "\r\n")) {
            return error.BadZldData;
        }
        try records.append(allocator, .{
            .key = dat[position..absolute_end],
            .block = readU32(dat, absolute_end + 2),
            .index = readU32(dat, absolute_end + 6),
        });
        position = absolute_end + 12;
    }

    const entries = try allocator.alloc(ZEntry, records.items.len);
    for (records.items, entries) |record, *entry| {
        if (record.block >= blocks.len) return error.BadZldData;
        const block = blocks[record.block];
        if (record.index >= block.spans.len) return error.BadZldData;
        const span = block.spans[record.index];
        entry.* = .{
            .key = record.key,
            .text = block.data[span.offset .. span.offset + span.length],
        };
    }
    return entries;
}

fn isSpace(byte: u8) bool {
    return byte == ' ' or byte == '\t' or byte == '\r' or byte == '\n';
}

fn isDigit(byte: u8) bool {
    return byte >= '0' and byte <= '9';
}

fn appendCodepoint(out: *std.ArrayList(u8), allocator: std.mem.Allocator, codepoint: u21) !void {
    var buffer: [4]u8 = undefined;
    const length = std.unicode.utf8Encode(codepoint, &buffer) catch {
        try out.appendSlice(allocator, "\xEF\xBF\xBD");
        return;
    };
    try out.appendSlice(allocator, buffer[0..length]);
}

fn decodeEntity(out: *std.ArrayList(u8), allocator: std.mem.Allocator, bytes: []const u8, end: usize) !usize {
    const body = bytes[1..end];
    if (std.mem.eql(u8, body, "amp")) try out.append(allocator, '&') else if (std.mem.eql(u8, body, "lt")) try out.append(allocator, '<') else if (std.mem.eql(u8, body, "gt")) try out.append(allocator, '>') else if (std.mem.eql(u8, body, "quot")) try out.append(allocator, '"') else if (std.mem.eql(u8, body, "apos")) try out.append(allocator, '\'') else if (body.len > 1 and body[0] == '#') {
        const hex = body.len > 2 and (body[1] == 'x' or body[1] == 'X');
        const digits = if (hex) body[2..] else body[1..];
        const value = std.fmt.parseInt(u32, digits, if (hex) 16 else 10) catch {
            try out.append(allocator, '&');
            return end + 1;
        };
        if (value > 0x10FFFF or (value >= 0xD800 and value <= 0xDFFF)) {
            try out.appendSlice(allocator, "\xEF\xBF\xBD");
        } else {
            try appendCodepoint(out, allocator, @intCast(value));
        }
    } else {
        try out.append(allocator, '&');
        return 1;
    }
    return end + 1;
}

fn flatten(allocator: std.mem.Allocator, raw: []const u8, strip_markup: bool, replace_8a: bool, bad_8a: *u32) ![]u8 {
    var out: std.ArrayList(u8) = .empty;
    var pending_space = false;
    var index: usize = 0;
    while (index < raw.len) {
        const byte = raw[index];
        if (byte == 0) {
            index += 1;
            continue;
        }
        if (replace_8a and byte == 0x8A) {
            try out.appendSlice(allocator, "\xEF\xBF\xBD");
            bad_8a.* += 1;
            pending_space = false;
            index += 1;
            continue;
        }
        if (strip_markup and byte == '<') {
            if (std.mem.indexOfScalar(u8, raw[index..], '>')) |tag_end| {
                // Every stripped tag is a separator already, so <lb/> needs no
                // special case here.
                pending_space = true;
                index += tag_end + 1;
                continue;
            }
        }
        if (strip_markup and byte == '&') {
            if (std.mem.indexOfScalar(u8, raw[index..], ';')) |semicolon| {
                const end = index + semicolon;
                if (end - index <= 12) {
                    const consumed = try decodeEntity(&out, allocator, raw[index..end], end - index);
                    index += consumed;
                    pending_space = false;
                    continue;
                }
            }
        }
        if (isSpace(byte)) {
            pending_space = true;
            index += 1;
            continue;
        }
        if (pending_space and out.items.len > 0 and out.items[out.items.len - 1] != ' ') {
            try out.append(allocator, ' ');
        }
        try out.append(allocator, byte);
        pending_space = false;
        index += 1;
    }
    while (out.items.len > 0 and out.items[out.items.len - 1] == ' ') {
        out.items.len -= 1;
    }
    return out.toOwnedSlice(allocator);
}

fn addText(allocator: std.mem.Allocator, pool: *std.ArrayList(u8), text: []const u8) !Span {
    const offset: u32 = @intCast(pool.items.len);
    try pool.appendSlice(allocator, text);
    return .{ .offset = offset, .length = @intCast(text.len) };
}

fn allDigits(bytes: []const u8) bool {
    if (bytes.len == 0) return false;
    for (bytes) |byte| if (!isDigit(byte)) return false;
    return true;
}

fn parseDigits(bytes: []const u8) !u32 {
    if (bytes.len == 0) return error.BadNumber;
    var value: u32 = 0;
    for (bytes) |byte| {
        if (!isDigit(byte)) return error.BadNumber;
        value = value * 10 + @as(u32, byte - '0');
    }
    return value;
}

fn fillGreek(allocator: std.mem.Allocator, entries: []const ZEntry, table: []Span, pool: *std.ArrayList(u8), stats: *BuildStats) !void {
    for (entries) |entry| {
        if (entry.key.len != 5 or !allDigits(entry.key)) {
            // Keep only five-digit integer keys; suffix keys are placeholders.
            if (entry.key.len > 5) stats.greek_suffix += 1;
            continue;
        }
        const number = parseDigits(entry.key) catch continue;
        if (number == 0) continue;
        if (number > GreekCount) {
            stats.greek_extra_stub += 1;
            continue;
        }
        if (std.mem.indexOf(u8, entry.text, "@@@@") != null) {
            stats.greek_stub += 1;
            continue;
        }
        const text = try flatten(allocator, entry.text, true, false, &stats.bad_8a);
        if (text.len == 0) continue;
        table[number - 1] = try addText(allocator, pool, text);
        stats.greek_primary += 1;
    }
}

fn fillBdb(allocator: std.mem.Allocator, entries: []const ZEntry, table: []Span, pool: *std.ArrayList(u8), stats: *BuildStats) !void {
    for (entries) |entry| {
        if (entry.key.len != 5 or entry.key[0] != 'H') continue;
        const number = parseDigits(entry.key[1..]) catch continue;
        if (number < 1 or number > HebrewCount) continue;
        const text = try flatten(allocator, entry.text, true, false, &stats.bad_8a);
        if (text.len == 0) continue;
        table[number - 1] = try addText(allocator, pool, text);
        stats.hebrew_scholarly += 1;
    }
}

fn fillHebrewRaw(allocator: std.mem.Allocator, dat: []const u8, idx: []const u8, table: []Span, pool: *std.ArrayList(u8), stats: *BuildStats) !void {
    if (idx.len % 6 != 0) return error.BadRawIndex;
    var record_index: usize = 1;
    while (record_index < idx.len / 6) : (record_index += 1) {
        const offset = readU32(idx, record_index * 6);
        const length = readU16(idx, record_index * 6 + 4);
        if (offset > dat.len or length > dat.len - offset) return error.BadRawData;
        const raw = dat[offset .. offset + length];
        const newline = std.mem.indexOfScalar(u8, raw, '\n') orelse
            return error.BadRawData;
        if (newline < 6) return error.BadRawData;
        const number = parseDigits(raw[0..5]) catch return error.BadRawData;
        if (number < 1 or number > HebrewCount) return error.BadRawData;
        const text = try flatten(allocator, raw[newline + 1 ..], false, true, &stats.bad_8a);
        if (text.len == 0) continue;
        table[number - 1] = try addText(allocator, pool, text);
        stats.hebrew_primary += 1;
    }
}

const BuildStats = struct {
    greek_missing: u32 = 0,
    greek_primary: u32 = 0,
    greek_stub: u32 = 0,
    greek_extra_stub: u32 = 0,
    greek_suffix: u32 = 0,
    hebrew_primary: u32 = 0,
    hebrew_scholarly: u32 = 0,
    bad_8a: u32 = 0,
};

fn appendDiff(list: *std.ArrayList(u8), allocator: std.mem.Allocator, comptime format: []const u8, args: anytype) !void {
    const line = try std.fmt.allocPrint(allocator, format, args);
    try list.appendSlice(allocator, line);
    try list.append(allocator, '\n');
}

fn findNumber(bytes: []const u8, needle: []const u8, start: usize) ?usize {
    if (start >= bytes.len) return null;
    const found = std.mem.indexOf(u8, bytes[start..], needle) orelse return null;
    return start + found + needle.len;
}

fn parseWitnessNumbers(allocator: std.mem.Allocator, bytes: []const u8, needle: []const u8, count: u32) ![]bool {
    const present = try allocator.alloc(bool, count);
    @memset(present, false);
    var position: usize = 0;
    while (findNumber(bytes, needle, position)) |value_start| {
        var end = value_start;
        while (end < bytes.len and isDigit(bytes[end])) : (end += 1) {}
        if (end > value_start) {
            const number = parseDigits(bytes[value_start..end]) catch 0;
            if (number >= 1 and number <= count) present[number - 1] = true;
        }
        position = if (end < bytes.len) end + 1 else bytes.len;
    }
    return present;
}

fn witnessCount(present: []const bool) u32 {
    var count: u32 = 0;
    for (present) |value| if (value) {
        count += 1;
    };
    return count;
}

fn differenceReport(allocator: std.mem.Allocator, greek_primary: []const Span, hebrew_primary: []const Span, hebrew_scholarly: []const Span, greek_present: []const bool, hebrew_present: []const bool, abbott_entries: u32, stats: *BuildStats) ![]u8 {
    var list: std.ArrayList(u8) = .empty;
    var hebrew_missing: u32 = 0;
    var bdb_missing: u32 = 0;
    for (greek_primary, 0..) |span, index| {
        if (greek_present[index] and span.length == 0) {
            stats.greek_missing += 1;
            try appendDiff(&list, allocator, "greek-primary-missing {d}", .{index + 1});
        }
    }
    for (hebrew_primary, 0..) |span, index| {
        if (hebrew_present[index] and span.length == 0) {
            hebrew_missing += 1;
            try appendDiff(&list, allocator, "hebrew-primary-missing {d}", .{index + 1});
        }
    }
    for (hebrew_scholarly, 0..) |span, index| {
        if (hebrew_present[index] and span.length == 0) {
            bdb_missing += 1;
            try appendDiff(&list, allocator, "bdb-missing {d}", .{index + 1});
        }
    }
    try appendDiff(&list, allocator, "witness-greek-present {d}", .{witnessCount(greek_present)});
    try appendDiff(&list, allocator, "witness-hebrew-present {d}", .{witnessCount(hebrew_present)});
    try appendDiff(&list, allocator, "greek-primary-missing-count {d}", .{stats.greek_missing});
    try appendDiff(&list, allocator, "hebrew-primary-missing-count {d}", .{hebrew_missing});
    try appendDiff(&list, allocator, "bdb-missing-count {d}", .{bdb_missing});
    try appendDiff(&list, allocator, "greek-stub-keys {d}", .{stats.greek_stub});
    try appendDiff(&list, allocator, "greek-extra-stub-keys {d}", .{stats.greek_extra_stub});
    try appendDiff(&list, allocator, "greek-suffix-keys {d}", .{stats.greek_suffix});
    try appendDiff(&list, allocator, "replacement-0x8a {d}", .{stats.bad_8a});
    try appendDiff(&list, allocator, "abbott-entries {d} (unmapped: Greek scholarly table is empty by ruling)", .{abbott_entries});
    try appendDiff(&list, allocator, "no-witness-text-was-shipped", .{});
    return list.toOwnedSlice(allocator);
}

fn validateBlob(blob: []const u8) !void {
    if (blob.len < HeaderBytes) return error.BadBlob;
    if (!std.mem.eql(u8, blob[0..8], "USFXLEX1")) return error.BadBlob;
    if (readU32(blob, 8) != 1 or readU32(blob, 12) != HeaderBytes or readU32(blob, 16) != blob.len) return error.BadBlob;
    const pool_offset = readU32(blob, 20);
    const pool_length = readU32(blob, 24);
    if (pool_offset != PoolOffset or pool_length != blob.len - pool_offset) {
        return error.BadBlob;
    }
    if (readU32(blob, 28) != 4) return error.BadBlob;
    const tables = [_]struct { base: u32, count: u32, offset: u32 }{
        .{ .base = readU32(blob, 36), .count = readU32(blob, 40), .offset = readU32(blob, 44) },
        .{ .base = readU32(blob, 48), .count = readU32(blob, 52), .offset = readU32(blob, 56) },
        .{ .base = readU32(blob, 60), .count = readU32(blob, 64), .offset = readU32(blob, 68) },
        .{ .base = readU32(blob, 72), .count = readU32(blob, 76), .offset = readU32(blob, 80) },
    };
    var previous_end: u64 = HeaderBytes;
    for (tables, 0..) |table, index| {
        const expected_count = if (index == 1 or index == 3) GreekCount else HebrewCount;
        if (table.base != 1 or table.count != expected_count) return error.BadBlob;
        if (table.offset % 4 != 0 or table.offset < HeaderBytes) return error.BadBlob;
        const end = @as(u64, table.offset) + @as(u64, table.count) * 8;
        if (table.offset < previous_end or end > pool_offset) return error.BadBlob;
        previous_end = end;
        var position = table.offset;
        while (position < end) : (position += 8) {
            const span_offset = readU32(blob, position);
            const span_length = readU32(blob, position + 4);
            if (span_length == 0) {
                if (span_offset != 0) return error.BadBlob;
            } else if (@as(u64, span_offset) + span_length > pool_length) {
                return error.BadBlob;
            }
        }
    }
}

fn writeBlob(allocator: std.mem.Allocator, pool: []const u8, tables: [4][]const Span) ![]u8 {
    const blob_length = @as(u64, PoolOffset) + pool.len;
    if (blob_length > std.math.maxInt(u32)) return error.BlobTooLarge;
    const blob = try allocator.alloc(u8, @intCast(blob_length));
    @memset(blob, 0);
    @memcpy(blob[0..8], "USFXLEX1");
    putU32(blob, 8, 1);
    putU32(blob, 12, HeaderBytes);
    putU32(blob, 16, @intCast(blob_length));
    putU32(blob, 20, PoolOffset);
    putU32(blob, 24, @intCast(pool.len));
    putU32(blob, 28, 4);
    const bases = [_]u32{ 1, 1, 1, 1 };
    const counts = [_]u32{ HebrewCount, GreekCount, HebrewCount, GreekCount };
    var table_offset = HeaderBytes;
    for (tables, 0..) |table, table_index| {
        putU32(blob, 36 + table_index * 12, bases[table_index]);
        putU32(blob, 40 + table_index * 12, counts[table_index]);
        putU32(blob, 44 + table_index * 12, table_offset);
        for (table, 0..) |span, index| {
            putU32(blob, table_offset + index * 8, span.offset);
            putU32(blob, table_offset + index * 8 + 4, span.length);
        }
        table_offset += @intCast(table.len * 8);
    }
    @memcpy(blob[PoolOffset..], pool);
    try validateBlob(blob);
    return blob;
}

pub fn main() !void {
    var threaded: std.Io.Threaded = .init(std.heap.page_allocator, .{});
    defer threaded.deinit();
    const io = threaded.io();
    const dir = std.Io.Dir.cwd();
    var arena = std.heap.ArenaAllocator.init(std.heap.page_allocator);
    defer arena.deinit();
    const allocator = arena.allocator();

    const greek_entries = try loadZld(io, dir, allocator, GreekPath);
    const bdb_entries = try loadZld(io, dir, allocator, BdbPath);
    const abbott_entries = try loadZld(io, dir, allocator, AbbottPath);
    const hebrew_dat = try readRequired(io, dir, HebrewPath ++ ".dat", allocator);
    const hebrew_idx = try readRequired(io, dir, HebrewPath ++ ".idx", allocator);
    const osis_greek = try readRequired(io, dir, OsisGreekPath, allocator);
    const osis_hebrew = try readRequired(io, dir, OsisHebrewPath, allocator);

    const primary_hebrew = try allocator.alloc(Span, HebrewCount);
    const primary_greek = try allocator.alloc(Span, GreekCount);
    const scholarly_hebrew = try allocator.alloc(Span, HebrewCount);
    const scholarly_greek = try allocator.alloc(Span, GreekCount);
    @memset(primary_hebrew, .{});
    @memset(primary_greek, .{});
    @memset(scholarly_hebrew, .{});
    @memset(scholarly_greek, .{});

    var pool: std.ArrayList(u8) = .empty;
    var stats = BuildStats{};
    try fillGreek(allocator, greek_entries, primary_greek, &pool, &stats);
    try fillBdb(allocator, bdb_entries, scholarly_hebrew, &pool, &stats);
    try fillHebrewRaw(allocator, hebrew_dat, hebrew_idx, primary_hebrew, &pool, &stats);

    const greek_present = try parseWitnessNumbers(allocator, osis_greek, "<entry strongs=\"", GreekCount);
    const hebrew_present = try parseWitnessNumbers(allocator, osis_hebrew, "<div type=\"entry\" n=\"", HebrewCount);
    const differences = try differenceReport(allocator, primary_greek, primary_hebrew, scholarly_hebrew, greek_present, hebrew_present, @intCast(abbott_entries.len), &stats);
    const blob = try writeBlob(allocator, pool.items, .{
        primary_hebrew, primary_greek, scholarly_hebrew, scholarly_greek,
    });
    try dir.writeFile(io, .{ .sub_path = BlobPath, .data = blob });
    try dir.writeFile(io, .{ .sub_path = DiffPath, .data = differences });

    std.debug.print(
        "lexicon: primary Hebrew {d}, primary Greek {d}, BDB {d}, Greek scholarly {d}; Abbott parsed {d}\n",
        .{ stats.hebrew_primary, stats.greek_primary, stats.hebrew_scholarly, 0, abbott_entries.len },
    );
    std.debug.print(
        "lexicon: pool {d} bytes, blob {d} bytes; Greek gaps/stubs/extra/suffix {d}/{d}/{d}/{d}; 0x8a replacements {d}\n",
        .{ pool.items.len, blob.len, stats.greek_missing, stats.greek_stub, stats.greek_extra_stub, stats.greek_suffix, stats.bad_8a },
    );
    std.debug.print("lexicon: wrote {s} and {s}\n", .{ BlobPath, DiffPath });
}
