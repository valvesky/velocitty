//! Showing a drawn frame in a window's buffer: centered, clipped, padded
//! with the background, and after the first copy only its damaged rows.
const std = @import("std");
const Frame = @import("draw.zig").Frame;

/// A window buffer (`stride` pixels per row).
pub const Target = struct {
    pixels: []u32,
    width: u32,
    height: u32,
    stride: u32,

    pub const Origin = struct { x: u32, y: u32, w: u32, h: u32 };

    /// Where `frame` sits in the buffer: centered, clipped.
    pub fn origin(self: Target, frame: *const Frame) Origin {
        const ox: u32 = if (self.width > frame.width) (self.width - frame.width) / 2 else 0;
        const oy: u32 = if (self.height > frame.height) (self.height - frame.height) / 2 else 0;
        return .{ .x = ox, .y = oy, .w = @min(self.width -| ox, frame.width), .h = @min(self.height -| oy, frame.height) };
    }

    fn fill(self: Target, frame: *const Frame, bg: u32) void {
        const o = self.origin(frame);
        if (o.x == 0 and o.y == 0 and o.w == self.width and o.w == frame.width and o.h == self.height and o.h == frame.height and self.stride == frame.width) {
            @memcpy(self.pixels[0..frame.pixels.len], frame.pixels);
            return;
        }
        var y: u32 = 0;
        while (y < self.height) : (y += 1) {
            const row = self.pixels[y * self.stride ..][0..self.width];
            if (y < o.y or y >= o.y + o.h or o.w == 0) {
                @memset(row, bg);
                continue;
            }
            @memset(row[0..o.x], bg);
            @memcpy(row[o.x..][0..o.w], frame.pixels[(y - o.y) * frame.width ..][0..o.w]);
            @memset(row[o.x + o.w ..], bg);
        }
    }
};

/// What an update changed in the target, to be shown.
pub const Shown = union(enum) {
    none,
    all,
    /// Buffer rows `y..y + h`.
    rows: struct { y: u32, h: u32 },
};

/// Remembers what the target holds, so that an unchanged one only takes
/// the frame's damaged rows.
pub const Presenter = struct {
    pixels: ?[*]u32 = null,
    dst_w: u32 = 0,
    dst_h: u32 = 0,
    stride: u32 = 0,
    src_w: u32 = 0,
    src_h: u32 = 0,
    bg: u32 = 0,
    /// Set on expose/resize: the window may not hold the last present.
    force: bool = true,

    /// Copy what `dst` lacks of `frame`, padded with `bg`.
    pub fn update(self: *Presenter, dst: Target, frame: *const Frame, bg: u32) Shown {
        const same = !self.force and self.pixels == dst.pixels.ptr and self.dst_w == dst.width and
            self.dst_h == dst.height and self.stride == dst.stride and self.src_w == frame.width and
            self.src_h == frame.height and self.bg == bg;
        if (!same) {
            dst.fill(frame, bg);
            self.* = .{
                .pixels = dst.pixels.ptr,
                .dst_w = dst.width,
                .dst_h = dst.height,
                .stride = dst.stride,
                .src_w = frame.width,
                .src_h = frame.height,
                .bg = bg,
                .force = false,
            };
            return .all;
        }
        const damage = frame.damage() orelse return .none;
        const o = dst.origin(frame);
        const rows = @min(damage.h, o.h -| damage.y);
        var y: u32 = 0;
        while (y < rows) : (y += 1) {
            const d = dst.pixels[(damage.y + y + o.y) * dst.stride + o.x ..][0..o.w];
            @memcpy(d, frame.pixels[(damage.y + y) * frame.width ..][0..o.w]);
        }
        return .{ .rows = .{ .y = o.y + damage.y, .h = rows } };
    }
};

test "a frame is centered with padding, then only its damage is copied" {
    const gpa = std.testing.allocator;
    var frame = try Frame.init(gpa, 2, 2);
    defer frame.deinit();
    @memset(frame.pixels, 7);
    var buf: [4 * 4]u32 = @splat(0);
    const dst: Target = .{ .pixels = &buf, .width = 4, .height = 4, .stride = 4 };
    var p: Presenter = .{};
    try std.testing.expectEqual(Shown.all, p.update(dst, &frame, 1));
    try std.testing.expectEqualSlices(u32, &.{ 1, 1, 1, 1, 1, 7, 7, 1, 1, 7, 7, 1, 1, 1, 1, 1 }, &buf);
    frame.pixels[2] = 9; // row 1
    frame.dirty_full = false;
    frame.dirty_y = 1;
    frame.dirty_h = 1;
    const shown = p.update(dst, &frame, 1);
    try std.testing.expectEqual(@as(u32, 2), shown.rows.y);
    try std.testing.expectEqual(@as(u32, 9), buf[2 * 4 + 1]);
}
