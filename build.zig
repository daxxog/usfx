// build.zig — build the usfx C library and its test suite with zig cc.
//
// `zig build test` compiles every C source with -Wall -Wextra -Werror and runs
// the suite. -Dsanitize adds AddressSanitizer and UBSan for the test build.
//
// SPDX-License-Identifier: MIT

const std = @import("std");

const OptimizeMode = std.builtin.OptimizeMode;

const c_flags = [_][]const u8{
    "-std=c11",
    "-Wall",
    "-Wextra",
    "-Werror",
};

const c_flags_sanitized = [_][]const u8{
    "-std=c11",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-fno-omit-frame-pointer",
};

// The freestanding libc replacement defines its own memcpy and must not have
// compiler builtins substituted behind its back; the library sources keep the
// normal c_flags so their hot loops stay optimizable.
const c_flags_wasm_runtime = [_][]const u8{
    "-std=c11",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-fno-builtin",
};

// Library sources, one file per concern. Keep this list in sync with src/.
const lib_sources = [_][]const u8{
    "src/usfx.c",
    "src/tags.c",
    "src/parser.c",
    "src/stream.c",
    "src/render_common.c",
    "src/render_html.c",
    "src/render_usfm.c",
    "src/search.c",
    "src/render_search.c",
    "src/lexicon.c",
    "src/route.c",
};

// The native library and test builds must never pull in the freestanding
// adapter or the libc replacement; both are only for the wasm step.
comptime {
    for (lib_sources) |source| {
        if (std.mem.eql(u8, source, "src/wasm_main.c") or
            std.mem.eql(u8, source, "src/wasm_runtime.c"))
        {
            @compileError("wasm-only source listed in native lib_sources");
        }
    }
}

const test_sources = [_][]const u8{
    "test/test_parser.c",
    "test/test_stream.c",
    "test/test_render_html.c",
    "test/test_render_usfm.c",
    "test/test_wasm_layout.c",
    "test/test_search.c",
    "test/test_study.c",
    "test/test_lexicon.c",
    "test/test_route.c",
};

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const sanitize_description = "Build tests with AddressSanitizer and UBSan";
    const sanitize = b.option(bool, "sanitize", sanitize_description) orelse false;
    const port = b.option(u16, "port", "Port for the local demo server (default 8080)") orelse 8080;

    const flags: []const []const u8 = if (sanitize) &c_flags_sanitized else &c_flags;

    // Neither Zig 0.16 nor Apple clang on this host ships libclang_rt.fuzzer,
    // so -fsanitize=fuzzer,address cannot link. This step builds the same
    // LLVMFuzzerTestOneInput target with test/fuzz_driver.c under ASan+UBSan;
    // on a host with libFuzzer, compile test/fuzz_compile.c alone instead.
    // Seed with: mkdir -p cache/fuzz_corpus and copy a few KiB slices of the
    // fixture there (cache/ is gitignored). Run: zig build fuzz-run.
    const fuzz_step = b.step("fuzz", "Build the libFuzzer compile target");
    const fuzz_output = b.cache_root.join(b.allocator, &.{"fuzz_compile"}) catch
        @panic("out of memory");
    const fuzz_build = b.addSystemCommand(&.{
        b.graph.zig_exe,
        "cc",
        "-std=c11",
        "-g",
        "-O1",
        "-fsanitize=address,undefined",
        "-Isrc",
        "test/fuzz_compile.c",
        "test/fuzz_driver.c",
        "src/usfx.c",
        "src/tags.c",
        "src/parser.c",
        "src/stream.c",
        "src/render_common.c",
        "src/render_html.c",
        "src/render_usfm.c",
        "src/search.c",
        "src/render_search.c",
        "src/lexicon.c",
        "src/route.c",
        "-o",
        fuzz_output,
    });
    fuzz_step.dependOn(&fuzz_build.step);

    const fuzz_run = b.addSystemCommand(&.{ fuzz_output, "cache/fuzz_corpus", "60" });
    fuzz_run.step.dependOn(&fuzz_build.step);
    const fuzz_run_step = b.step("fuzz-run", "Run the compile fuzzer for 60 seconds");
    fuzz_run_step.dependOn(&fuzz_run.step);

    // ---------------------------------------------------------------------
    // WASM module (M4). One fixed 280 MiB memory, ReleaseSafe by default, no
    // libc. src/wasm_main.c is deliberately absent from lib_sources: it must
    // only ever be compiled by this step.
    // ---------------------------------------------------------------------
    const opt_desc = "Wasm optimization mode (default ReleaseSafe)";
    const wasm_optimize = b.option(OptimizeMode, "wasm-optimize", opt_desc) orelse .ReleaseSafe;
    // Shared 24 MiB input, four document slots (two full Bibles, Greek NT,
    // Hebrew OT), and the lexicon.
    const wasm_memory_bytes: u64 = 280 * 1024 * 1024;
    const wasm_stack_bytes: u64 = 256 * 1024;
    const wasm_target = b.resolveTargetQuery(.{
        .cpu_arch = .wasm32,
        .os_tag = .freestanding,
    });
    const wasm_module = b.createModule(.{
        .target = wasm_target,
        .optimize = wasm_optimize,
        .link_libc = false,
        .root_source_file = null,
    });
    wasm_module.addIncludePath(b.path("src"));
    wasm_module.addIncludePath(b.path("src/wasm_include"));
    wasm_module.addCSourceFiles(.{
        .root = b.path("."),
        .files = &(lib_sources ++ [_][]const u8{"src/wasm_main.c"}),
        .flags = &c_flags,
    });
    wasm_module.addCSourceFiles(.{
        .root = b.path("."),
        .files = &.{"src/wasm_runtime.c"},
        .flags = &c_flags_wasm_runtime,
    });
    const wasm_executable = b.addExecutable(.{
        .name = "usfx",
        .root_module = wasm_module,
    });
    wasm_executable.entry = .disabled;
    wasm_executable.export_memory = true;
    wasm_executable.initial_memory = wasm_memory_bytes;
    wasm_executable.max_memory = wasm_memory_bytes;
    wasm_executable.stack_size = wasm_stack_bytes;

    const wasm_bin = wasm_executable.getEmittedBin();
    const wasm_install = b.addInstallFileWithDir(wasm_bin, .prefix, "usfx.wasm");
    const wasm_step = b.step("wasm", "Build zig-out/usfx.wasm");
    wasm_step.dependOn(&wasm_install.step);

    const index_path = b.path("web/index.html");
    const web_index = b.addInstallFileWithDir(index_path, .prefix, "web/index.html");
    const app_path = b.path("web/app.js");
    const web_app = b.addInstallFileWithDir(app_path, .prefix, "web/app.js");
    const web_wasm = b.addInstallFileWithDir(wasm_bin, .prefix, "web/usfx.wasm");
    const fixture_path = b.path("cache/web/eng-web_usfx.xml");
    const web_fixture = b.addInstallFileWithDir(fixture_path, .prefix, "web/fixture.usfx.xml");
    const greek_path = b.path("cache/grcbyz/grcbyz_usfx.xml");
    const web_greek = b.addInstallFileWithDir(greek_path, .prefix, "web/greek.usfx.xml");
    const kjv_path = b.path("cache/kjv/eng-kjv2006_usfx.xml");
    const web_kjv = b.addInstallFileWithDir(kjv_path, .prefix, "web/kjv.usfx.xml");
    const hebrew_path = b.path("cache/hebrew/hboMT_usfx.xml");
    const web_hebrew = b.addInstallFileWithDir(hebrew_path, .prefix, "web/hebrew.usfx.xml");
    const lexicon_path = b.path("cache/lexicon/lexicon.bin");
    const web_lexicon = b.addInstallFileWithDir(lexicon_path, .prefix, "web/lexicon.bin");
    const web_step = b.step("web", "Build zig-out/web for the demo");
    web_step.dependOn(&web_index.step);
    web_step.dependOn(&web_app.step);
    web_step.dependOn(&web_wasm.step);
    web_step.dependOn(&web_fixture.step);
    web_step.dependOn(&web_greek.step);
    web_step.dependOn(&web_kjv.step);
    web_step.dependOn(&web_hebrew.step);
    web_step.dependOn(&web_lexicon.step);

    // `zig build serve` builds the demo and runs the local static server. The
    // server executable is a host Zig program, not a shell script, so the
    // command works without nested zig invocations.
    const serve_module = b.createModule(.{
        .root_source_file = b.path("scripts/serve.zig"),
        .target = b.graph.host,
        .optimize = .Debug,
    });
    const serve_executable = b.addExecutable(.{
        .name = "serve",
        .root_module = serve_module,
    });
    const serve_run = b.addRunArtifact(serve_executable);
    const port_text = std.fmt.allocPrint(b.allocator, "{d}", .{port}) catch
        @panic("out of memory");
    serve_run.addArgs(&.{ "--port", port_text });
    serve_run.step.dependOn(web_step);
    const serve_step = b.step("serve", "Run the local demo server (default 127.0.0.1:8080)");
    serve_step.dependOn(&serve_run.step);

    const test_step = b.step("test", "Build and run the C test suite");

    inline for (test_sources) |test_source| {
        const suite_name = stripDirectory(std.fs.path.basename(test_source));

        const module = b.createModule(.{
            // Thin Zig shim: the C suite defines usfx_test_main() and this
            // calls it, so the executable entry point stays Zig-owned.
            .root_source_file = b.path("test/main.zig"),
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        });
        module.addIncludePath(b.path("src"));
        module.addCSourceFiles(.{
            .root = b.path("."),
            .files = &(lib_sources ++ [_][]const u8{test_source}),
            .flags = flags,
        });
        if (sanitize) {
            // Setting sanitize_c on the module instruments the C sources AND
            // links the sanitizer runtime, unlike passing raw -fsanitize
            // flags (which leaves ASan symbols undefined at link time).
            module.sanitize_c = .full;
        }

        const suite = b.addExecutable(.{
            .name = suite_name,
            .root_module = module,
        });

        const run = b.addRunArtifact(suite);
        if (sanitize) {
            run.skip_foreign_checks = true;
        }
        test_step.dependOn(&run.step);
    }

    // The check step is the one CI entry point: tests, both install trees, and
    // a formatter gate so a drifted .zig file cannot land unnoticed.
    const fmt_check = b.addSystemCommand(&.{
        b.graph.zig_exe,
        "fmt",
        "--check",
        "build.zig",
        "scripts/build_hebrew_usfx.zig",
        "scripts/build_lexicon.zig",
        "scripts/fetch.zig",
        "scripts/serve.zig",
        "test/main.zig",
    });
    const check_step = b.step("check", "Run tests, wasm/web builds and zig fmt --check");
    check_step.dependOn(&fmt_check.step);
    check_step.dependOn(test_step);
    check_step.dependOn(wasm_step);
    check_step.dependOn(web_step);
}

// "test/test_parser.c" -> "test_parser". Suite binaries live next to the build
// cache, so the directory part only adds noise.
fn stripDirectory(path: []const u8) []const u8 {
    const dot = std.mem.lastIndexOfScalar(u8, path, '.') orelse path.len;
    return path[0..dot];
}
