//! Root of `zig build test`: every source file with tests is listed here.
const builtin = @import("builtin");

test {
    _ = @import("charsets.zig");
    _ = @import("circbuffer.zig");
    _ = @import("csi.zig");
    _ = @import("ctlstring.zig");
    _ = @import("csiparse.zig");
    _ = @import("debug.zig");
    _ = @import("desktop.zig");
    _ = @import("diagnostics.zig");
    _ = @import("draw.zig");
    _ = @import("draw/box.zig");
    _ = @import("firehose_test.zig");
    _ = @import("fontfile.zig");
    _ = @import("fontsource.zig");
    _ = @import("grid.zig");
    _ = @import("host.zig");
    _ = @import("hyperlinks.zig");
    _ = @import("image.zig");
    _ = @import("input.zig");
    _ = @import("kitty.zig");
    _ = @import("link.zig");
    _ = @import("main.zig");
    _ = @import("port_test.zig");
    _ = @import("preparser.zig");
    _ = @import("present.zig");
    _ = @import("scheme.zig");
    _ = @import("select.zig");
    _ = @import("simd.zig");
    _ = @import("sixel.zig");
    _ = @import("type.zig");
    _ = @import("type/atlas.zig");
    _ = @import("type/cache.zig");
    _ = @import("type/cbdt.zig");
    _ = @import("unicode/eastasian.zig");
    _ = @import("unicode/grapheme.zig");
    _ = @import("type/sbix.zig");
    _ = @import("type/sfnt.zig");
    _ = @import("type/truetype.zig");
    _ = @import("vt.zig");
    // The benchmark drives a Linux PTY.
    if (builtin.os.tag == .linux) _ = @import("bench.zig");
}

test "every source file with tests is listed above" {
    const std = @import("std");
    const io = std.testing.io;
    const list = @embedFile("tests.zig");
    var dir = try std.Io.Dir.cwd().openDir(io, "src", .{ .iterate = true });
    defer dir.close(io);
    var walker = try dir.walk(std.testing.allocator);
    defer walker.deinit();
    while (try walker.next(io)) |entry| {
        if (entry.kind != .file or !std.mem.endsWith(u8, entry.path, ".zig")) continue;
        if (std.mem.eql(u8, entry.path, "tests.zig")) continue;
        const source = try dir.readFileAlloc(io, entry.path, std.testing.allocator, .limited(16 << 20));
        defer std.testing.allocator.free(source);
        if (!std.mem.startsWith(u8, source, "test ") and std.mem.indexOf(u8, source, "\ntest ") == null) continue;
        var buf: [256]u8 = undefined;
        const import = try std.fmt.bufPrint(&buf, "@import(\"{s}\")", .{entry.path});
        // Imports use '/' on every OS; the walk gives Windows separators there.
        std.mem.replaceScalar(u8, import, '\\', '/');
        if (std.mem.indexOf(u8, list, import) == null) {
            std.debug.print("src/{s} has tests but src/tests.zig does not import it\n", .{entry.path});
            return error.TestNotListed;
        }
    }
}

test "every test program in tests/ is built by build.zig" {
    const std = @import("std");
    const io = std.testing.io;
    const build_zig = try std.Io.Dir.cwd().readFileAlloc(io, "build.zig", std.testing.allocator, .limited(1 << 20));
    defer std.testing.allocator.free(build_zig);
    var dir = try std.Io.Dir.cwd().openDir(io, "tests", .{ .iterate = true });
    defer dir.close(io);
    var it = dir.iterate();
    while (try it.next(io)) |entry| {
        const ext = std.fs.path.extension(entry.name);
        if (entry.kind != .file or !(std.mem.eql(u8, ext, ".c") or std.mem.eql(u8, ext, ".zig"))) continue;
        // Listed as a C source, or by name with its .zig/.c pair.
        var a: [256]u8 = undefined;
        var b: [256]u8 = undefined;
        const path = try std.fmt.bufPrint(&a, "\"tests/{s}\"", .{entry.name});
        const stem = try std.fmt.bufPrint(&b, "\"{s}\"", .{std.fs.path.stem(entry.name)});
        if (std.mem.indexOf(u8, build_zig, path) == null and std.mem.indexOf(u8, build_zig, stem) == null) {
            std.debug.print("tests/{s} is not built by build.zig\n", .{entry.name});
            return error.TestNotBuilt;
        }
    }
}
