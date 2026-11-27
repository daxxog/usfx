// fetch.zig — download the USFX schema and test fixtures into cache/.
//
// Downloads use curl as a child process: std.http's TLS surface has churned
// across Zig releases, while curl is stable and ubiquitous on the platforms
// we target. Everything else about scripting stays in Zig.
//
// Idempotent: existing files are left alone, so re-running is cheap. curl
// creates intermediate directories via --create-dirs.
//
// SPDX-License-Identifier: MIT

const std = @import("std");

const Resource = struct {
    url: []const u8,
    path: []const u8,
    description: []const u8,
    // When set, a downloaded zip is extracted here (unzip -o) so tests and
    // the server can read the files directly without a manual step.
    unzip_dir: ?[]const u8 = null,
    // When set, extract only this member (flattened) instead of the whole zip.
    // eBible bundles BookNames/metadata beside the USFX; only the XML is used.
    unzip_member: ?[]const u8 = null,
};

const resources = [_]Resource{
    .{
        .url = "https://ebible.org/usfx.xsd",
        .path = "cache/usfx.xsd",
        .description = "USFX XML schema (source of truth for the tag vocabulary)",
    },
    .{
        .url = "https://ebible.org/Scriptures/eng-webbe_usfx.zip",
        .path = "cache/eng-webbe_usfx.zip",
        .description = "World English Bible British Edition, USFX (small integration fixture)",
        .unzip_dir = "cache/webbe",
    },
    .{
        .url = "https://ebible.org/Scriptures/eng-web_usfx.zip",
        .path = "cache/eng-web_usfx.zip",
        .description = "World English Bible, USFX (full-Bible integration fixture)",
        .unzip_dir = "cache/web",
    },
    // Provenance: the 1904 Patriarchal Greek NT is public domain. eBible
    // regenerated this USFX edition with Haiola in October 2026; it is the
    // default second pane because its Strong's tags align with the WEB's.
    .{
        .url = "https://eBible.org/Scriptures/grcbyz_usfx.zip",
        .path = "cache/grcbyz_usfx.zip",
        .description = "1904 Patriarchal Greek NT, USFX (public domain, Haiola regeneration Oct 2026)",
        .unzip_dir = "cache/grcbyz",
    },
    .{
        .url = "https://ebible.org/Scriptures/eng-webbe_usfm.zip",
        .path = "cache/eng-webbe_usfm.zip",
        .description = "WEB British Edition, USFM (round-trip differential fixture)",
        .unzip_dir = "cache/usfm",
    },
    .{
        .url = "https://ebible.org/Scriptures/eng-web_usfm.zip",
        .path = "cache/eng-web_usfm.zip",
        .description = "World English Bible, USFM (round-trip differential fixture)",
    },
    // Provenance: the 2006 King James Version is public domain (UK letters
    // patent notwithstanding). eBible ships it with Strong's numbers, so it
    // supplies the tagged NT for the third slot.
    .{
        .url = "https://ebible.org/Scriptures/eng-kjv2006_usfx.zip",
        .path = "cache/eng-kjv2006_usfx.zip",
        .description = "King James Version 2006, USFX with Strong's numbers (public domain)",
        .unzip_dir = "cache/kjv",
        .unzip_member = "eng-kjv2006_usfx.xml",
    },
    // Provenance: TAHOT is (c) Tyndale House, Cambridge and STEP Bible, CC BY
    // 4.0. It may be included in software with attribution; see
    // https://stepbible.github.io/STEPBible-Data . Four parts are needed
    // because GitHub caps single-file size; they are straight TSV files.
    .{
        .url = "https://raw.githubusercontent.com/STEPBible/STEPBible-Data/master/Translators%20Amalgamated%20OT%2BNT/TAHOT%20Gen-Deu%20-%20Translators%20Amalgamated%20Hebrew%20OT%20-%20STEPBible.org%20CC%20BY.txt",
        .path = "cache/tahot/TAHOT_Gen-Deu.txt",
        .description = "STEP Bible TAHOT Hebrew OT, Genesis-Deuteronomy (CC BY 4.0)",
    },
    .{
        .url = "https://raw.githubusercontent.com/STEPBible/STEPBible-Data/master/Translators%20Amalgamated%20OT%2BNT/TAHOT%20Jos-Est%20-%20Translators%20Amalgamated%20Hebrew%20OT%20-%20STEPBible.org%20CC%20BY.txt",
        .path = "cache/tahot/TAHOT_Jos-Est.txt",
        .description = "STEP Bible TAHOT Hebrew OT, Joshua-Esther (CC BY 4.0)",
    },
    .{
        .url = "https://raw.githubusercontent.com/STEPBible/STEPBible-Data/master/Translators%20Amalgamated%20OT%2BNT/TAHOT%20Job-Sng%20-%20Translators%20Amalgamated%20Hebrew%20OT%20-%20STEPBible.org%20CC%20BY.txt",
        .path = "cache/tahot/TAHOT_Job-Sng.txt",
        .description = "STEP Bible TAHOT Hebrew OT, Job-Song of Songs (CC BY 4.0)",
    },
    .{
        .url = "https://raw.githubusercontent.com/STEPBible/STEPBible-Data/master/Translators%20Amalgamated%20OT%2BNT/TAHOT%20Isa-Mal%20-%20Translators%20Amalgamated%20Hebrew%20OT%20-%20STEPBible.org%20CC%20BY.txt",
        .path = "cache/tahot/TAHOT_Isa-Mal.txt",
        .description = "STEP Bible TAHOT Hebrew OT, Isaiah-Malachi (CC BY 4.0)",
    },
    .{
        .url = "https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/StrongsGreek.zip",
        .path = "cache/lexicon/StrongsGreek.zip",
        .description = "Strong's Greek dictionary, CrossWire Sword raw module (Dec 2023)",
        .unzip_dir = "cache/lexicon/StrongsGreek",
    },
    .{
        .url = "https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/StrongsHebrew.zip",
        .path = "cache/lexicon/StrongsHebrew.zip",
        .description = "Strong's Hebrew dictionary, CrossWire Sword raw module (2013)",
        .unzip_dir = "cache/lexicon/StrongsHebrew",
    },
    .{
        .url = "https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/AbbottSmith.zip",
        .path = "cache/lexicon/AbbottSmith.zip",
        .description = "Abbott-Smith Greek lexicon, CrossWire Sword raw module (2022)",
        .unzip_dir = "cache/lexicon/AbbottSmith",
    },
    .{
        .url = "https://www.crosswire.org/ftpmirror/pub/sword/packages/rawzip/BDBGlosses_Strongs.zip",
        .path = "cache/lexicon/BDBGlosses_Strongs.zip",
        .description = "BDB glosses keyed to Strong's Hebrew, CrossWire Sword module (2015)",
        .unzip_dir = "cache/lexicon/BDBGlosses_Strongs",
    },
    .{
        .url = "https://raw.githubusercontent.com/openscriptures/strongs/master/hebrew/StrongHebrewG.xml",
        .path = "cache/lexicon/osis-hebrew.xml",
        .description = "OpenScriptures Hebrew Strong's OSIS (validation witness only)",
    },
    .{
        .url = "https://raw.githubusercontent.com/openscriptures/strongs/master/greek/StrongsGreekDictionaryXML_1.4/strongsgreek.xml",
        .path = "cache/lexicon/osis-greek.xml",
        .description = "OpenScriptures Greek Strong's OSIS (validation witness only)",
    },
};

pub fn main() !void {
    var threaded: std.Io.Threaded = .init(std.heap.page_allocator, .{});
    defer threaded.deinit();
    const io = threaded.io();
    const dir = std.Io.Dir.cwd();

    for (resources) |resource| {
        // Skip only when the zip AND its extraction are both present, so a
        // cached zip with a missing extraction directory is still unzipped.
        var already_have = false;
        if (dir.access(io, resource.path, .{})) |_| {
            already_have = true;
            if (resource.unzip_dir) |unzip_dir| {
                if (dir.access(io, unzip_dir, .{})) |_| {
                    // Both the archive and its extraction are present.
                } else |_| {
                    // The archive exists but the extracted files do not; fetch
                    // and unzip again rather than silently leaving a missing
                    // cache directory.
                    already_have = false;
                }
            }
        } else |_| {}
        if (already_have) {
            std.debug.print("skip  {s} (already cached)\n", .{resource.path});
            continue;
        }

        std.debug.print("fetch {s} — {s}\n", .{ resource.path, resource.description });
        const result = std.process.run(std.heap.page_allocator, io, .{
            .argv = &.{ "curl", "-fsSL", "--create-dirs", "-o", resource.path, resource.url },
        }) catch |error_value| {
            std.debug.print("error: failed to start curl: {s}\n", .{@errorName(error_value)});
            return error_value;
        };
        switch (result.term) {
            .exited => |code| if (code != 0) {
                std.debug.print("error: curl exited {d} for {s}\n", .{ code, resource.url });
                if (result.stderr.len > 0) {
                    std.debug.print("{s}\n", .{result.stderr});
                }
                return error.FetchFailed;
            },
            else => {
                std.debug.print("error: curl terminated abnormally for {s}\n", .{resource.url});
                return error.FetchFailed;
            },
        }

        if (resource.unzip_dir) |unzip_dir| {
            var argv: [8][]const u8 = undefined;
            var argc: usize = 0;
            argv[argc] = "unzip";
            argc += 1;
            argv[argc] = "-o";
            argc += 1;
            argv[argc] = "-q";
            argc += 1;
            if (resource.unzip_member != null) {
                argv[argc] = "-j";
                argc += 1; // options must precede the archive
            }
            argv[argc] = resource.path;
            argc += 1;
            if (resource.unzip_member) |member| {
                argv[argc] = member;
                argc += 1;
            }
            argv[argc] = "-d";
            argc += 1;
            argv[argc] = unzip_dir;
            argc += 1;
            const unzip_result = std.process.run(std.heap.page_allocator, io, .{
                .argv = argv[0..argc],
            }) catch |error_value| {
                std.debug.print("error: failed to start unzip: {s}\n", .{@errorName(error_value)});
                return error_value;
            };
            switch (unzip_result.term) {
                .exited => |code| if (code != 0) {
                    std.debug.print("error: unzip exited {d} for {s}\n", .{ code, resource.path });
                    if (unzip_result.stderr.len > 0) {
                        std.debug.print("{s}\n", .{unzip_result.stderr});
                    }
                    return error.FetchFailed;
                },
                else => {
                    std.debug.print("error: unzip terminated abnormally for {s}\n", .{resource.path});
                    return error.FetchFailed;
                },
            }
            std.debug.print("unzip {s} -> {s}\n", .{ resource.path, unzip_dir });
        }
    }

    std.debug.print("done\n", .{});
}
