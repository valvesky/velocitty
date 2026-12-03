//! RGBA bitmaps, and the PNG, JPEG and GIF decoders in image.c (Wuffs;
//! also Apple's CgBI PNGs).

/// Decoded pixels: `width * height` RGBA, four bytes each.
pub const Bitmap = struct {
    width: u32,
    height: u32,
    rgba: []u8,
};

/// Pixels image.c decoded, owned by it until `deinit`.
pub const Decoded = struct {
    width: u32,
    height: u32,
    rgba: []const u8,
    ptr: [*]u8,

    pub fn deinit(self: Decoded) void {
        zt_image_free(self.ptr);
    }
};

/// Largest width or height image.c decodes (its `ZT_IMAGE_MAX_DIMENSION`).
pub const max_dimension = 4096;

/// Whether `data` starts like an image `decode` takes (PNG, JPEG, GIF).
pub fn isEncoded(data: []const u8) bool {
    return zt_image_is_encoded(data.ptr, data.len) != 0;
}

/// Decode PNG, JPEG or GIF `data`; null when it is none of them, is
/// corrupt, or is larger than `max_dimension` either way.
pub fn decode(data: []const u8) ?Decoded {
    var w: c_int = 0;
    var h: c_int = 0;
    var ptr: ?[*]u8 = null;
    if (zt_image_load_rgba(data.ptr, @intCast(data.len), &w, &h, &ptr) == 0) return null;
    const p = ptr orelse return null;
    if (w <= 0 or h <= 0) {
        zt_image_free(p);
        return null;
    }
    const width: u32 = @intCast(w);
    const height: u32 = @intCast(h);
    return .{ .width = width, .height = height, .rgba = p[0 .. @as(usize, width) * height * 4], .ptr = p };
}

/// The size in an encoded image's header. 1: found (`w`, `h` set); 0:
/// invalid; other values: `data` (a prefix unless `whole`) is too short.
pub fn info(data: []const u8, whole: bool, w: *u32, h: *u32) i32 {
    var cw: c_int = 0;
    var ch: c_int = 0;
    const r = zt_image_info(data.ptr, data.len, @intFromBool(whole), &cw, &ch);
    if (r == 1) {
        w.* = @intCast(cw);
        h.* = @intCast(ch);
    }
    return r;
}

extern fn zt_image_load_rgba(data: [*]const u8, len: c_int, w: *c_int, h: *c_int, out: *?[*]u8) callconv(.c) c_int;
extern fn zt_image_free(p: [*]u8) callconv(.c) void;
extern fn zt_image_info(data: [*]const u8, len: usize, closed: c_int, w: *c_int, h: *c_int) callconv(.c) c_int;
extern fn zt_image_max_dimension() callconv(.c) c_uint;
extern fn zt_image_is_encoded(data: [*]const u8, len: usize) callconv(.c) c_int;

test "max_dimension is image.c's" {
    try @import("std").testing.expectEqual(@as(c_uint, max_dimension), zt_image_max_dimension());
}
