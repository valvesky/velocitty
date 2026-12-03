//! Installed fonts for tests. A family the machine lacks skips the test
//! instead of letting it pass without checking anything.
const std = @import("std");
const builtin = @import("builtin");
const FontFile = @import("fontfile.zig");

/// That family's face (not a substitute) in `style`. Free with
/// `deinit(std.testing.allocator)`.
pub fn load(family: []const u8, style: FontFile.Style) !FontFile.Font {
    const gpa = std.testing.allocator;
    if (builtin.os.tag != .linux) return FontFile.native(gpa, family, style, true) catch |err| switch (err) {
        error.FontNotFound => error.SkipZigTest,
        else => err,
    };
    var buf: [FontFile.max_pattern]u8 = undefined;
    // No environment: fontconfig reads only the system configuration, so a
    // user's family aliases cannot turn a present font into a skip.
    const found = FontFile.match(gpa, try FontFile.pattern(&buf, family, style), family, .none) catch |err| switch (err) {
        error.QueryFailed => return error.SkipZigTest,
        else => return err,
    };
    const face = found orelse return error.SkipZigTest;
    defer gpa.free(face.path);
    return .{ .bytes = try FontFile.read(std.testing.io, gpa, face.path), .index = face.index };
}
