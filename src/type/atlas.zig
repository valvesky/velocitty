//! Glyph atlases with a shelf packer.

const std = @import("std");
const assert = std.debug.assert;

pub const Rect = struct {
    x: u32,
    y: u32,
    w: u32,
    h: u32,
};

/// A shelf-packed glyph atlas of `Pixel`s: u8 coverage for outlines, u32
/// (AARRGGBB) for color bitmaps.
pub fn Atlas(comptime Pixel: type) type {
    return struct {
        const Self = @This();

        allocator: std.mem.Allocator,
        width: u32,
        height: u32,
        pixels: []Pixel,
        shelf_x: u32 = 0,
        shelf_y: u32 = 0,
        shelf_h: u32 = 0,

        pub fn init(allocator: std.mem.Allocator, width: u32, height: u32) std.mem.Allocator.Error!Self {
            assert(width > 0);
            assert(height > 0);
            const pixels = try allocator.alloc(Pixel, width * height);
            @memset(pixels, 0);
            return .{ .allocator = allocator, .width = width, .height = height, .pixels = pixels };
        }

        pub fn deinit(self: *Self) void {
            self.allocator.free(self.pixels);
            self.* = undefined;
        }

        pub fn pack(self: *Self, w: u32, h: u32) ?Rect {
            assert(w > 0);
            assert(h > 0);
            if (w > self.width or h > self.height) return null;
            if (self.shelf_x + w > self.width) {
                self.shelf_y += self.shelf_h;
                self.shelf_x = 0;
                self.shelf_h = 0;
            }
            if (self.shelf_y + h > self.height) return null;
            const rect: Rect = .{ .x = self.shelf_x, .y = self.shelf_y, .w = w, .h = h };
            self.shelf_x += w;
            if (h > self.shelf_h) self.shelf_h = h;
            return rect;
        }

        /// Copy a bitmap into `rect`: coverage bytes, or RGBA bytes for a
        /// u32 atlas.
        pub fn blit(self: *Self, rect: Rect, src: []const u8) void {
            assert(src.len == rect.w * rect.h * @sizeOf(Pixel));
            var row: u32 = 0;
            while (row < rect.h) : (row += 1) {
                const dst = self.pixels[(rect.y + row) * self.width + rect.x ..][0..rect.w];
                const line = src[row * rect.w * @sizeOf(Pixel) ..][0 .. rect.w * @sizeOf(Pixel)];
                if (Pixel == u8) {
                    @memcpy(dst, line);
                } else for (dst, 0..) |*px, col| {
                    const p = line[col * 4 ..][0..4];
                    px.* = (@as(u32, p[3]) << 24) | (@as(u32, p[0]) << 16) | (@as(u32, p[1]) << 8) | p[2];
                }
            }
        }

        pub fn clear(self: *Self) void {
            @memset(self.pixels[0 .. (self.shelf_y + self.shelf_h) * self.width], 0);
            self.shelf_x = 0;
            self.shelf_y = 0;
            self.shelf_h = 0;
        }
    };
}

test "shelf pack wrap and fill" {
    const gpa = std.testing.allocator;
    var atlas = try Atlas(u8).init(gpa, 8, 8);
    defer atlas.deinit();

    const a = atlas.pack(5, 3).?;
    try std.testing.expectEqual(@as(u32, 0), a.x);
    try std.testing.expectEqual(@as(u32, 0), a.y);
    const b = atlas.pack(4, 3).?;
    try std.testing.expectEqual(@as(u32, 0), b.x);
    try std.testing.expectEqual(@as(u32, 3), b.y);
    try std.testing.expect(atlas.pack(8, 8) == null);
    atlas.clear();
    try std.testing.expect(atlas.pack(8, 8) != null);
}

test "blit writes coverage" {
    const gpa = std.testing.allocator;
    var atlas = try Atlas(u8).init(gpa, 4, 2);
    defer atlas.deinit();
    const rect = atlas.pack(2, 1).?;
    atlas.blit(rect, &.{ 9, 8 });
    try std.testing.expectEqual(@as(u8, 9), atlas.pixels[0]);
    try std.testing.expectEqual(@as(u8, 8), atlas.pixels[1]);
    try std.testing.expectEqual(@as(u8, 0), atlas.pixels[2]);
}
