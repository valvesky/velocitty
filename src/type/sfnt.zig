//! What every sfnt (TrueType/OpenType) font reader here shares: tables,
//! cmap lookups, big-endian reads, and the glyph bitmaps rasterizers return.
const std = @import("std");

pub const Error = error{
    InvalidFont,
    GlyphNotFound,
} || std.mem.Allocator.Error;

/// A rasterized glyph: coverage bytes, or RGBA bytes when `color`.
pub const Bitmap = struct {
    width: u16,
    height: u16,
    bearing_x: i16,
    bearing_y: i16,
    /// In pixels.
    advance: f32,
    pixels: []u8,
    color: bool = false,
};

/// A face's metrics for every glyph source: head's units per em, hhea's
/// line metrics and maxp's glyph count, and hmtx's advances.
pub const HMetrics = struct {
    units_per_em: u16,
    ascender: i16,
    descender: i16,
    line_gap: i16,
    num_glyphs: u16,
    num_h_metrics: u16,
    hmtx: []const u8,

    pub fn parseAt(bytes: []const u8, offset: usize) ?HMetrics {
        const head = findTable(bytes, offset, "head") orelse return null;
        const hhea = findTable(bytes, offset, "hhea") orelse return null;
        const hmtx = findTable(bytes, offset, "hmtx") orelse return null;
        const maxp = findTable(bytes, offset, "maxp") orelse return null;
        if (head.len < 20 or hhea.len < 36 or maxp.len < 6) return null;
        const units_per_em = read(u16, head, 18).?;
        const num_h_metrics = read(u16, hhea, 34).?;
        if (units_per_em == 0 or num_h_metrics == 0 or hmtx.len / 4 < num_h_metrics) return null;
        return .{
            .units_per_em = units_per_em,
            .ascender = read(i16, hhea, 4).?,
            .descender = read(i16, hhea, 6).?,
            .line_gap = read(i16, hhea, 8).?,
            .num_glyphs = read(u16, maxp, 4).?,
            .num_h_metrics = num_h_metrics,
            .hmtx = hmtx,
        };
    }

    /// In font units; glyphs past the long metrics share the last advance.
    pub fn advanceWidth(self: HMetrics, gid: u16) u16 {
        return read(u16, self.hmtx, @as(usize, @min(gid, self.num_h_metrics - 1)) * 4).?;
    }
};

/// Largest side of a color glyph bitmap, in pixels.
const max_color_side = 512;

pub const Rgba = struct { pixels: []u8, width: u16, height: u16 };

/// `src` (`sw` x `sh` RGBA) box-filtered to `scale` times its size, at most
/// `max_color_side` pixels a side.
pub fn scaleRgba(allocator: std.mem.Allocator, src: []const u8, sw: u32, sh: u32, scale: f32) std.mem.Allocator.Error!Rgba {
    const dw: u32 = @intFromFloat(@min(max_color_side, @max(1, @round(@as(f32, @floatFromInt(sw)) * scale))));
    const dh: u32 = @intFromFloat(@min(max_color_side, @max(1, @round(@as(f32, @floatFromInt(sh)) * scale))));
    const pixels = try allocator.alloc(u8, @as(usize, dw) * dh * 4);
    downsampleRgba(src, sw, sh, pixels, dw, dh);
    return .{ .pixels = pixels, .width = @intCast(dw), .height = @intCast(dh) };
}

/// Box-filter `src` (`sw` x `sh` RGBA) into `dst` (`dw` x `dh`).
fn downsampleRgba(src: []const u8, sw: u32, sh: u32, dst: []u8, dw: u32, dh: u32) void {
    if (dw == sw and dh == sh) {
        @memcpy(dst, src);
        return;
    }
    var y: u32 = 0;
    while (y < dh) : (y += 1) {
        const y0 = y * sh / dh;
        const y1 = @max(y0 + 1, (y + 1) * sh / dh);
        var x: u32 = 0;
        while (x < dw) : (x += 1) {
            const x0 = x * sw / dw;
            const x1 = @max(x0 + 1, (x + 1) * sw / dw);
            var r: u32 = 0;
            var g: u32 = 0;
            var b: u32 = 0;
            var a: u32 = 0;
            var n: u32 = 0;
            var sy = y0;
            while (sy < y1) : (sy += 1) {
                var sx = x0;
                while (sx < x1) : (sx += 1) {
                    const i = (@as(usize, sy) * sw + sx) * 4;
                    r += src[i];
                    g += src[i + 1];
                    b += src[i + 2];
                    a += src[i + 3];
                    n += 1;
                }
            }
            const o = (@as(usize, y) * dw + x) * 4;
            if (n == 0) {
                dst[o] = 0;
                dst[o + 1] = 0;
                dst[o + 2] = 0;
                dst[o + 3] = 0;
            } else {
                dst[o] = @intCast(r / n);
                dst[o + 1] = @intCast(g / n);
                dst[o + 2] = @intCast(b / n);
                dst[o + 3] = @intCast(a / n);
            }
        }
    }
}

/// Table `tag` of the sfnt whose directory starts at `offset` (0, or a
/// collection member's).
pub fn findTable(bytes: []const u8, offset: usize, tag: *const [4]u8) ?[]const u8 {
    if (offset > bytes.len or bytes.len - offset < 12) return null;
    const n = read(u16, bytes, offset + 4) orelse return null;
    var i: u16 = 0;
    var off: usize = offset + 12;
    while (i < n) : (i += 1) {
        if (off + 16 > bytes.len) return null;
        if (std.mem.eql(u8, bytes[off..][0..4], tag)) {
            const to = read(u32, bytes, off + 8) orelse return null;
            const tl = read(u32, bytes, off + 12) orelse return null;
            if (to > bytes.len or tl > bytes.len - to) return null;
            return bytes[to .. to + tl];
        }
        off += 16;
    }
    return null;
}

pub fn cmapLookup(cmap: []const u8, cp: u21) ?u16 {
    if (cmap.len < 4) return null;
    const nsub = read(u16, cmap, 2) orelse return null;
    var i: u16 = 0;
    var best: ?u16 = null;
    while (i < nsub) : (i += 1) {
        const rec = 4 + @as(usize, i) * 8;
        if (rec + 8 > cmap.len) break;
        const plat = read(u16, cmap, rec) orelse break;
        const enc = read(u16, cmap, rec + 2) orelse break;
        const off = read(u32, cmap, rec + 4) orelse break;
        if (off >= cmap.len) continue;
        const fmt = read(u16, cmap, off) orelse continue;
        const gid = switch (fmt) {
            4 => cmapFmt4(cmap[off..], cp),
            12 => cmapFmt12(cmap[off..], cp),
            else => null,
        };
        if (gid) |g| {
            if (g == 0) continue;
            // Prefer Unicode full repertoire (platform 0 or Win UCS-4).
            if ((plat == 0 and enc >= 4) or (plat == 3 and enc == 10)) return g;
            best = g;
        }
    }
    return best;
}

fn cmapFmt4(t: []const u8, cp: u21) ?u16 {
    if (cp > 0xFFFF or t.len < 16) return null;
    const seg_count_x2 = read(u16, t, 6) orelse return null;
    if (seg_count_x2 < 2 or seg_count_x2 % 2 != 0) return null;
    const seg_count: usize = seg_count_x2 / 2;
    const end_at: usize = 14;
    const start_at = end_at + seg_count_x2 + 2;
    const delta_at = start_at + seg_count_x2;
    const range_at = delta_at + seg_count_x2;
    if (range_at + seg_count_x2 > t.len) return null;
    const c16: u16 = @intCast(cp);
    var s: usize = 0;
    while (s < seg_count) : (s += 1) {
        const end = read(u16, t, end_at + s * 2) orelse return null;
        if (c16 > end) continue;
        const start = read(u16, t, start_at + s * 2) orelse return null;
        if (c16 < start) return null;
        const delta = read(i16, t, delta_at + s * 2) orelse return null;
        const range = read(u16, t, range_at + s * 2) orelse return null;
        if (range == 0) {
            return c16 +% @as(u16, @bitCast(delta));
        }
        const ro = range_at + s * 2 + range + (c16 - start) * 2;
        const g = read(u16, t, ro) orelse return null;
        if (g == 0) return null;
        return g +% @as(u16, @bitCast(delta));
    }
    return null;
}

fn cmapFmt12(t: []const u8, cp: u21) ?u16 {
    if (t.len < 16) return null;
    const ngroups = read(u32, t, 12) orelse return null;
    if (ngroups > (t.len - 16) / 12) return null;
    var lo: u32 = 0;
    var hi = ngroups;
    while (lo < hi) {
        const mid = lo + (hi - lo) / 2;
        const rec = 16 + mid * 12;
        const start = read(u32, t, rec) orelse return null;
        const end = read(u32, t, rec + 4) orelse return null;
        if (cp < start) {
            hi = mid;
        } else if (cp > end) {
            lo = mid + 1;
        } else {
            const start_gid = read(u32, t, rec + 8) orelse return null;
            if (start_gid > 0xFFFF or cp - start > 0xFFFF - start_gid) return null;
            const gid = start_gid + (cp - start);
            return @intCast(gid);
        }
    }
    return null;
}

/// A big-endian integer at `at`, if `bytes` holds it.
pub fn read(comptime T: type, bytes: []const u8, at: usize) ?T {
    if (at > bytes.len or bytes.len - at < @sizeOf(T)) return null;
    return std.mem.readInt(T, bytes[at..][0..@sizeOf(T)], .big);
}
