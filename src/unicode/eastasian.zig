const std = @import("std");
const assert = std.debug.assert;

const Range = struct {
    lo: u21,
    hi: u21,
};

const wide_ranges = [_]Range{
    .{ .lo = 0x1100, .hi = 0x115F },
    .{ .lo = 0x2329, .hi = 0x232A },
    .{ .lo = 0x2E80, .hi = 0x303E },
    .{ .lo = 0x3040, .hi = 0xA4CF },
    .{ .lo = 0xAC00, .hi = 0xD7A3 },
    .{ .lo = 0xF900, .hi = 0xFAFF },
    .{ .lo = 0xFE10, .hi = 0xFE19 },
    .{ .lo = 0xFE30, .hi = 0xFE6F },
    .{ .lo = 0xFF00, .hi = 0xFF60 },
    .{ .lo = 0xFFE0, .hi = 0xFFE6 },
    .{ .lo = 0x1AFF0, .hi = 0x1B122 },
    .{ .lo = 0x1B130, .hi = 0x1B152 },
    .{ .lo = 0x1B164, .hi = 0x1B167 },
    .{ .lo = 0x1B170, .hi = 0x1B2FF },
    .{ .lo = 0x20000, .hi = 0x2FFFD },
    .{ .lo = 0x30000, .hi = 0x3FFFD },
};

const emoji_ranges = [_]Range{
    .{ .lo = 0x231A, .hi = 0x231B },
    .{ .lo = 0x23E9, .hi = 0x23EC },
    .{ .lo = 0x23F0, .hi = 0x23F0 },
    .{ .lo = 0x23F3, .hi = 0x23F3 },
    .{ .lo = 0x25FD, .hi = 0x25FE },
    .{ .lo = 0x2614, .hi = 0x2615 },
    .{ .lo = 0x2648, .hi = 0x2653 },
    .{ .lo = 0x267F, .hi = 0x267F },
    .{ .lo = 0x2693, .hi = 0x2693 },
    .{ .lo = 0x26A1, .hi = 0x26A1 },
    .{ .lo = 0x26AA, .hi = 0x26AB },
    .{ .lo = 0x26BD, .hi = 0x26BE },
    .{ .lo = 0x26C4, .hi = 0x26C5 },
    .{ .lo = 0x26CE, .hi = 0x26CE },
    .{ .lo = 0x26D4, .hi = 0x26D4 },
    .{ .lo = 0x26EA, .hi = 0x26EA },
    .{ .lo = 0x26F2, .hi = 0x26F3 },
    .{ .lo = 0x26F5, .hi = 0x26F5 },
    .{ .lo = 0x26FA, .hi = 0x26FA },
    .{ .lo = 0x26FD, .hi = 0x26FD },
    .{ .lo = 0x2705, .hi = 0x2705 },
    .{ .lo = 0x270A, .hi = 0x270B },
    .{ .lo = 0x2728, .hi = 0x2728 },
    .{ .lo = 0x274C, .hi = 0x274C },
    .{ .lo = 0x274E, .hi = 0x274E },
    .{ .lo = 0x2753, .hi = 0x2755 },
    .{ .lo = 0x2757, .hi = 0x2757 },
    .{ .lo = 0x2795, .hi = 0x2797 },
    .{ .lo = 0x27B0, .hi = 0x27B0 },
    .{ .lo = 0x27BF, .hi = 0x27BF },
    .{ .lo = 0x2B1B, .hi = 0x2B1C },
    .{ .lo = 0x2B50, .hi = 0x2B50 },
    .{ .lo = 0x2B55, .hi = 0x2B55 },
    .{ .lo = 0x1F004, .hi = 0x1F004 },
    .{ .lo = 0x1F0CF, .hi = 0x1F0CF },
    .{ .lo = 0x1F18E, .hi = 0x1F18E },
    .{ .lo = 0x1F191, .hi = 0x1F19A },
    .{ .lo = 0x1F1E6, .hi = 0x1F1FF },
    .{ .lo = 0x1F201, .hi = 0x1F201 },
    .{ .lo = 0x1F21A, .hi = 0x1F21A },
    .{ .lo = 0x1F22F, .hi = 0x1F22F },
    .{ .lo = 0x1F232, .hi = 0x1F236 },
    .{ .lo = 0x1F238, .hi = 0x1F23A },
    .{ .lo = 0x1F250, .hi = 0x1F251 },
    .{ .lo = 0x1F300, .hi = 0x1F64F },
    .{ .lo = 0x1F680, .hi = 0x1F6FF },
    .{ .lo = 0x1F7E0, .hi = 0x1F7EB },
    .{ .lo = 0x1F7F0, .hi = 0x1F7F0 },
    .{ .lo = 0x1F900, .hi = 0x1F9FF },
    .{ .lo = 0x1FA70, .hi = 0x1FAFF },
};

const wide_bit: u8 = 1 << 0;
const emoji_bit: u8 = 1 << 1;

fn paint(table: *[0x10000]u8, ranges: []const Range, bit: u8) void {
    for (ranges) |r| {
        var cp: u32 = r.lo;
        if (cp > 0xFFFF) continue;
        const last = @min(@as(u32, r.hi), 0xFFFF);
        while (cp <= last) : (cp += 1) {
            table[cp] |= bit;
        }
    }
}

const bmp: [0x10000]u8 = blk: {
    @setEvalBranchQuota(500_000);
    var t: [0x10000]u8 = @splat(0);
    paint(&t, &wide_ranges, wide_bit);
    paint(&t, &emoji_ranges, emoji_bit);
    break :blk t;
};

/// Plane 1 is 256 pages of 256 code points. `pages[p] == 0` means empty;
/// otherwise `pages[p] - 1` indexes a 256-bit (32-byte) bitmap.
fn Plane1Tables(comptime lists: anytype) type {
    const page_count = blk: {
        var used: [256]bool = @splat(false);
        var n: usize = 0;
        for (lists) |ranges| {
            for (ranges) |r| {
                if (r.hi < 0x10000 or r.lo > 0x1FFFF) continue;
                const lo = @max(@as(u32, r.lo), 0x10000);
                const hi = @min(@as(u32, r.hi), 0x1FFFF);
                var p = (lo >> 8) & 0xFF;
                const last = (hi >> 8) & 0xFF;
                while (p <= last) : (p += 1) {
                    if (!used[p]) {
                        used[p] = true;
                        n += 1;
                    }
                }
            }
        }
        break :blk n;
    };

    return struct {
        const Data = struct {
            pages: [256]u8,
            bits: [page_count][32]u8,
        };

        const data: Data = blk: {
            @setEvalBranchQuota(200_000);
            var pages: [256]u8 = @splat(0);
            var bits: [page_count][32]u8 = undefined;
            for (&bits) |*row| row.* = @splat(0);
            var next: u8 = 1;
            for (lists) |ranges| {
                for (ranges) |r| {
                    if (r.hi < 0x10000 or r.lo > 0x1FFFF) continue;
                    var cp: u32 = @max(@as(u32, r.lo), 0x10000);
                    const last = @min(@as(u32, r.hi), 0x1FFFF);
                    while (cp <= last) : (cp += 1) {
                        const page: u8 = @truncate(cp >> 8);
                        var idx = pages[page];
                        if (idx == 0) {
                            idx = next;
                            pages[page] = next;
                            next += 1;
                        }
                        const lo: u8 = @truncate(cp);
                        bits[idx - 1][lo >> 3] |= @as(u8, 1) << @as(u3, @truncate(lo));
                    }
                }
            }
            break :blk .{ .pages = pages, .bits = bits };
        };

        inline fn has(cp: u21) bool {
            const idx = data.pages[@as(u8, @truncate(cp >> 8))];
            if (idx == 0) return false;
            const lo: u8 = @truncate(cp);
            return data.bits[idx - 1][lo >> 3] & (@as(u8, 1) << @as(u3, @truncate(lo))) != 0;
        }
    };
}

const plane1_cell = Plane1Tables(.{ &emoji_ranges, &wide_ranges });
const plane1_emoji = Plane1Tables(.{ &emoji_ranges });

fn inRanges(cp: u21, ranges: []const Range) bool {
    var lo: usize = 0;
    var hi: usize = ranges.len;
    while (lo < hi) {
        const mid = lo + (hi - lo) / 2;
        const r = ranges[mid];
        if (cp < r.lo) {
            hi = mid;
        } else if (cp > r.hi) {
            lo = mid + 1;
        } else {
            return true;
        }
    }
    return false;
}

pub fn isEmoji(cp: u21) bool {
    if (cp < 0x10000) return bmp[cp] & emoji_bit != 0;
    if (cp < 0x20000) return plane1_emoji.has(cp);
    return false;
}

pub fn cellWidth(cp: u21) u8 {
    if (cp < 0x10000) {
        return if (bmp[cp] & (wide_bit | emoji_bit) != 0) 2 else 1;
    }
    if (cp < 0x20000) {
        return if (plane1_cell.has(cp)) 2 else 1;
    }
    if (inRanges(cp, &wide_ranges)) return 2;
    return 1;
}

test "ascii narrow cjk wide emoji two cells" {
    try std.testing.expectEqual(@as(u8, 1), cellWidth('A'));
    try std.testing.expectEqual(@as(u8, 2), cellWidth('字'));
    try std.testing.expect(isEmoji(0x1F600));
    try std.testing.expectEqual(@as(u8, 2), cellWidth(0x1F600));
    try std.testing.expectEqual(@as(u8, 2), cellWidth(0x20000));
    try std.testing.expect(!isEmoji('字'));
    try std.testing.expectEqual(@as(u8, 1), cellWidth(0x00A1));
}

test "bmp table matches ranges" {
    var cp: u21 = 0;
    while (cp < 0x10000) : (cp += 1) {
        const p = bmp[cp];
        try std.testing.expectEqual(inRanges(cp, &wide_ranges), p & wide_bit != 0);
        try std.testing.expectEqual(inRanges(cp, &emoji_ranges), p & emoji_bit != 0);
        try std.testing.expectEqual(
            @as(u8, if (inRanges(cp, &emoji_ranges) or inRanges(cp, &wide_ranges)) 2 else 1),
            cellWidth(cp),
        );
    }
}

test "plane 1 page map matches ranges" {
    try std.testing.expectEqual(@as(u8, 2), cellWidth(0x1F600));
    try std.testing.expect(isEmoji(0x1F600));

    // U+1F000 Mahjong Tile East Wind: supplementary, neither emoji nor wide.
    try std.testing.expectEqual(inRanges(0x1F000, &emoji_ranges), isEmoji(0x1F000));
    try std.testing.expectEqual(
        @as(u8, if (inRanges(0x1F000, &emoji_ranges) or inRanges(0x1F000, &wide_ranges)) 2 else 1),
        cellWidth(0x1F000),
    );
    try std.testing.expectEqual(@as(u8, 1), cellWidth(0x1F000));
    try std.testing.expect(!isEmoji(0x1F000));

    // U+1B150 Small Hiragana Wo: plane-1 wide, not emoji.
    try std.testing.expect(inRanges(0x1B150, &wide_ranges));
    try std.testing.expect(!inRanges(0x1B150, &emoji_ranges));
    try std.testing.expectEqual(@as(u8, 2), cellWidth(0x1B150));
    try std.testing.expect(!isEmoji(0x1B150));

    var cp: u21 = 0x10000;
    while (cp < 0x20000) : (cp += 1) {
        try std.testing.expectEqual(inRanges(cp, &emoji_ranges), isEmoji(cp));
        try std.testing.expectEqual(
            @as(u8, if (inRanges(cp, &emoji_ranges) or inRanges(cp, &wide_ranges)) 2 else 1),
            cellWidth(cp),
        );
    }
}
