//! Control strings (OSC, DCS, APC, PM, SOS): their payload, their
//! terminator, and the base64 their payloads carry.
const std = @import("std");

/// `bytes` from `start` without the BEL or ST that ends it.
pub fn payload(bytes: []const u8, start: usize) []const u8 {
    var end = bytes.len;
    if (end > 0 and bytes[end - 1] == 0x07) {
        end -= 1;
    } else if (end >= 2 and bytes[end - 2] == 0x1b and bytes[end - 1] == '\\') {
        end -= 2;
    }
    if (start >= end) return &.{};
    return bytes[start..end];
}

/// The terminator a reply to `bytes` uses: the one it ended with.
pub fn terminator(bytes: []const u8) []const u8 {
    if (bytes.len > 0 and bytes[bytes.len - 1] == 0x07) return "\x07";
    return "\x1b\\";
}

/// Standard base64 that may hold whitespace and lack its padding; null
/// when empty, invalid or out of memory. The caller frees the result.
pub fn decodeBase64(allocator: std.mem.Allocator, src: []const u8) ?[]u8 {
    const dec = std.base64.standard.Decoder;
    if (src.len != 0 and src.len % 4 == 0 and std.mem.indexOfAny(u8, src, " \n\r\t") == null) {
        const n = dec.calcSizeForSlice(src) catch return null;
        const out = allocator.alloc(u8, n) catch return null;
        dec.decode(out, src) catch {
            allocator.free(out);
            return null;
        };
        return out;
    }
    var clean: std.ArrayList(u8) = .empty;
    defer clean.deinit(allocator);
    clean.ensureTotalCapacity(allocator, src.len + 3) catch return null;
    for (src) |ch| {
        switch (ch) {
            ' ', '\n', '\r', '\t' => {},
            else => clean.appendAssumeCapacity(ch),
        }
    }
    if (clean.items.len == 0) return null;
    const rem = clean.items.len % 4;
    if (rem != 0) clean.appendNTimesAssumeCapacity('=', 4 - rem);
    const n = dec.calcSizeForSlice(clean.items) catch return null;
    const out = allocator.alloc(u8, n) catch return null;
    dec.decode(out, clean.items) catch {
        allocator.free(out);
        return null;
    };
    return out;
}

test "payloads drop either terminator and base64 tolerates whitespace and missing padding" {
    try std.testing.expectEqualStrings("0;t", payload("\x1b]0;t\x07", 2));
    try std.testing.expectEqualStrings("0;t", payload("\x1b]0;t\x1b\\", 2));
    try std.testing.expectEqualStrings("\x07", terminator("\x1b]0;t\x07"));
    const out = decodeBase64(std.testing.allocator, "aGVs\nbG8").?;
    defer std.testing.allocator.free(out);
    try std.testing.expectEqualStrings("hello", out);
    try std.testing.expect(decodeBase64(std.testing.allocator, " \n") == null);
}
