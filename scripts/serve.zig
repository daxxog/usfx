// serve.zig — tiny static server for the M4 demo.
//
// It deliberately serves a closed route list, and every route resolves inside
// zig-out/web: the built demo files (index.html, app.js, usfx.wasm), the four
// USFX fixtures (fixture/greek/kjv/hebrew.usfx.xml) and the offline lexicon.bin.
// Nothing is served from cache/ and there is no directory traversal or generic
// serving.
//
// Usage: zig build serve   (or: zig run scripts/serve.zig)
//        <exe> [--port <N> | --port=<N>]   (default 8080; N must be 1..65535)
//
// SPDX-License-Identifier: MIT

const std = @import("std");

const default_port: u16 = 8080;
const request_bytes_max = 8192;
const file_bytes_max = 64 * 1024 * 1024;

fn routeFile(path: []const u8) ?[]const u8 {
    if (std.mem.eql(u8, path, "/") or std.mem.eql(u8, path, "/index.html")) {
        return "zig-out/web/index.html";
    }
    if (std.mem.eql(u8, path, "/app.js")) return "zig-out/web/app.js";
    if (std.mem.eql(u8, path, "/usfx.wasm")) return "zig-out/web/usfx.wasm";
    if (std.mem.eql(u8, path, "/fixture.usfx.xml")) return "zig-out/web/fixture.usfx.xml";
    if (std.mem.eql(u8, path, "/greek.usfx.xml")) return "zig-out/web/greek.usfx.xml";
    if (std.mem.eql(u8, path, "/kjv.usfx.xml")) return "zig-out/web/kjv.usfx.xml";
    if (std.mem.eql(u8, path, "/hebrew.usfx.xml")) return "zig-out/web/hebrew.usfx.xml";
    if (std.mem.eql(u8, path, "/lexicon.bin")) return "zig-out/web/lexicon.bin";
    return null;
}

fn mimeType(path: []const u8) []const u8 {
    if (std.mem.endsWith(u8, path, ".wasm")) return "application/wasm";
    if (std.mem.endsWith(u8, path, ".js")) return "text/javascript; charset=utf-8";
    if (std.mem.endsWith(u8, path, ".html")) return "text/html; charset=utf-8";
    if (std.mem.endsWith(u8, path, ".xml")) return "application/xml; charset=utf-8";
    if (std.mem.endsWith(u8, path, ".css")) return "text/css; charset=utf-8";
    return "application/octet-stream";
}

fn writeResponse(io: std.Io, stream: std.Io.net.Stream, status: []const u8, content_type: []const u8, body: []const u8, head_only: bool) !void {
    var buffer: [8192]u8 = undefined;
    var writer = stream.writer(io, &buffer);
    try writer.interface.print(
        "HTTP/1.1 {s}\r\nContent-Type: {s}\r\nContent-Length: {d}\r\n" ++
            "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
        .{ status, content_type, body.len },
    );
    if (!head_only) {
        try writer.interface.writeAll(body);
    }
    try writer.interface.flush();
}

fn handleConnection(io: std.Io, allocator: std.mem.Allocator, stream: std.Io.net.Stream) !void {
    var reader_buffer: [request_bytes_max]u8 = undefined;
    var reader = stream.reader(io, &reader_buffer);

    const request_line_raw = reader.interface.takeDelimiterExclusive('\n') catch {
        return writeResponse(io, stream, "400 Bad Request", "text/plain; charset=utf-8", "bad request\n", false);
    };
    const request_line = std.mem.trimEnd(u8, request_line_raw, "\r");

    // Drain headers up to the blank line. We do not need any of them.
    while (true) {
        const header_raw = reader.interface.takeDelimiterExclusive('\n') catch break;
        const header = std.mem.trimEnd(u8, header_raw, "\r");
        if (header.len == 0) break;
    }

    var fields = std.mem.splitScalar(u8, request_line, ' ');
    const method = fields.next() orelse "";
    const target_raw = fields.next() orelse "";
    const head_only = std.mem.eql(u8, method, "HEAD");
    if (!head_only and !std.mem.eql(u8, method, "GET")) {
        return writeResponse(io, stream, "405 Method Not Allowed", "text/plain; charset=utf-8", "method not allowed\n", false);
    }
    const target = if (std.mem.indexOfScalar(u8, target_raw, '?')) |query|
        target_raw[0..query]
    else
        target_raw;
    const path = routeFile(target) orelse {
        return writeResponse(io, stream, "404 Not Found", "text/plain; charset=utf-8", "not found\n", head_only);
    };

    const directory = std.Io.Dir.cwd();
    const bytes = directory.readFileAlloc(io, path, allocator, .limited(file_bytes_max)) catch {
        return writeResponse(io, stream, "404 Not Found", "text/plain; charset=utf-8", "not found\n", head_only);
    };
    defer allocator.free(bytes);
    try writeResponse(io, stream, "200 OK", mimeType(path), bytes, head_only);
}

fn usage() void {
    std.debug.print("usage: serve [--port <N> | --port=<N>]\n", .{});
}

fn invalidArgument(comptime format: []const u8, args: anytype) noreturn {
    std.debug.print("serve: " ++ format ++ "\n", args);
    usage();
    std.process.exit(2);
}

fn parsePortNumber(text: []const u8) u16 {
    const value = std.fmt.parseInt(u16, text, 10) catch
        invalidArgument("invalid port '{s}' (expected an integer in 1..65535)", .{text});
    if (value == 0) invalidArgument("invalid port 0 (port must be in 1..65535)", .{});
    return value;
}

// Zig 0.16 exposes argv through std.process.Init.Minimal, not argsAlloc.
fn parsePort(args: std.process.Args, allocator: std.mem.Allocator) u16 {
    var it = args.iterateAllocator(allocator) catch
        invalidArgument("out of memory while parsing arguments", .{});
    defer it.deinit();
    _ = it.skip(); // argv[0]

    var port: u16 = default_port;
    while (it.next()) |arg| {
        if (std.mem.eql(u8, arg, "--port")) {
            const value = it.next() orelse invalidArgument("--port requires a value", .{});
            port = parsePortNumber(value);
        } else if (std.mem.startsWith(u8, arg, "--port=")) {
            port = parsePortNumber(arg["--port=".len..]);
        } else {
            invalidArgument("unknown argument '{s}'", .{arg});
        }
    }
    return port;
}

pub fn main(init: std.process.Init.Minimal) !void {
    var threaded: std.Io.Threaded = .init(std.heap.page_allocator, .{});
    defer threaded.deinit();
    const io = threaded.io();
    const port = parsePort(init.args, std.heap.page_allocator);

    const address = try std.Io.net.IpAddress.parseIp4("127.0.0.1", port);
    var server = try address.listen(io, .{ .reuse_address = true });
    defer server.deinit(io);
    std.debug.print("serving http://127.0.0.1:{d}/ from zig-out/web (4 USFX fixtures + lexicon.bin)\n", .{port});

    while (true) {
        const stream = server.accept(io) catch |error_value| {
            std.debug.print("accept: {s}\n", .{@errorName(error_value)});
            continue;
        };
        handleConnection(io, std.heap.page_allocator, stream) catch |error_value| {
            std.debug.print("connection: {s}\n", .{@errorName(error_value)});
        };
        stream.close(io);
    }
}
