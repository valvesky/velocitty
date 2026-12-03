//! CBDT/CBLC color bitmap glyphs (Noto Color Emoji).

const std = @import("std");

const ImageCodec = @import("../image.zig");
const Sfnt = @import("sfnt.zig");
const Error = Sfnt.Error;
const Bitmap = Sfnt.Bitmap;

pub const ColorFont = struct {
    cmap: []const u8,
    cblc: []const u8,
    cbdt: []const u8,
    ppem: u8,
    strike_start: u16,
    strike_end: u16,
    index_array_off: u32,
    index_subtables: u32,

    pub fn parseAt(bytes: []const u8, offset: usize) ?ColorFont {
        const cblc = Sfnt.findTable(bytes, offset, "CBLC") orelse return null;
        const cbdt = Sfnt.findTable(bytes, offset, "CBDT") orelse return null;
        const cmap = Sfnt.findTable(bytes, offset, "cmap") orelse return null;
        if (cblc.len < 56) return null;

        const nsizes = Sfnt.read(u32, cblc, 4) orelse return null;
        if (nsizes == 0) return null;
        // The largest ppem strike.
        var best_i: u32 = 0;
        var best_ppem: u8 = 0;
        var i: u32 = 0;
        while (i < nsizes) : (i += 1) {
            const rec = 8 + i * 48;
            if (rec + 48 > cblc.len) break;
            const ppem = cblc[rec + 44];
            if (ppem >= best_ppem) {
                best_ppem = ppem;
                best_i = i;
            }
        }
        const rec = 8 + best_i * 48;
        const index_array_off = Sfnt.read(u32, cblc, rec) orelse return null;
        const nsub = Sfnt.read(u32, cblc, rec + 8) orelse return null;
        const start_g = Sfnt.read(u16, cblc, rec + 40) orelse return null;
        const end_g = Sfnt.read(u16, cblc, rec + 42) orelse return null;
        if (best_ppem == 0 or nsub == 0) return null;

        return .{
            .cmap = cmap,
            .cblc = cblc,
            .cbdt = cbdt,
            .ppem = best_ppem,
            .strike_start = start_g,
            .strike_end = end_g,
            .index_array_off = index_array_off,
            .index_subtables = nsub,
        };
    }

    pub fn glyphIndex(self: ColorFont, codepoint: u21) ?u16 {
        return Sfnt.cmapLookup(self.cmap, codepoint);
    }

    pub fn hasBitmap(self: ColorFont, gid: u16) bool {
        return self.bitmapSpan(gid) != null;
    }

    pub fn rasterize(self: ColorFont, allocator: std.mem.Allocator, gid: u16, size_px: f32) Error!?Bitmap {
        const span = self.bitmapSpan(gid) orelse return null;
        if (span.len < 9) return null;
        // Format 17: SmallGlyphMetrics (height, width, bearings, advance),
        // ULONG dataLen, PNG.
        const width = span[1];
        const bearing_x: i8 = @bitCast(span[2]);
        const bearing_y: i8 = @bitCast(span[3]);
        const advance = span[4];
        const data_len = Sfnt.read(u32, span, 5) orelse return null;
        if (9 + data_len > span.len) return null;
        const png = span[9 .. 9 + data_len];
        if (png.len < 8 or !std.mem.eql(u8, png[0..4], "\x89PNG")) return null;

        const decoded = ImageCodec.decode(png) orelse return null;
        defer decoded.deinit();
        const scale = size_px / @as(f32, @floatFromInt(self.ppem));
        const scaled = try Sfnt.scaleRgba(allocator, decoded.rgba, decoded.width, decoded.height, scale);
        const adv_src: f32 = if (advance != 0)
            @floatFromInt(advance)
        else if (width != 0)
            @floatFromInt(width)
        else
            @floatFromInt(decoded.width);
        return .{
            .width = scaled.width,
            .height = scaled.height,
            .bearing_x = @intFromFloat(@round(@as(f32, @floatFromInt(bearing_x)) * scale)),
            .bearing_y = @intFromFloat(@round(@as(f32, @floatFromInt(bearing_y)) * scale)),
            .advance = @max(1, @min(65535, @round(adv_src * scale))),
            .pixels = scaled.pixels,
            .color = true,
        };
    }

    fn bitmapSpan(self: ColorFont, gid: u16) ?[]const u8 {
        if (gid < self.strike_start or gid > self.strike_end) return null;
        const cblc = self.cblc;
        const base = self.index_array_off;
        var j: u32 = 0;
        while (j < self.index_subtables) : (j += 1) {
            const arr = base + j * 8;
            if (arr + 8 > cblc.len) return null;
            const first = Sfnt.read(u16, cblc, arr) orelse return null;
            const last = Sfnt.read(u16, cblc, arr + 2) orelse return null;
            const add = Sfnt.read(u32, cblc, arr + 4) orelse return null;
            if (gid < first or gid > last) continue;
            const st = base + add;
            if (st + 8 > cblc.len) return null;
            const index_format = Sfnt.read(u16, cblc, st) orelse return null;
            const image_format = Sfnt.read(u16, cblc, st + 2) orelse return null;
            const image_off = Sfnt.read(u32, cblc, st + 4) orelse return null;
            if (index_format != 1 or image_format != 17) return null;
            const k: u32 = gid - first;
            const o1_at = st + 8 + k * 4;
            const o2_at = o1_at + 4;
            if (o2_at + 4 > cblc.len) return null;
            const o1 = Sfnt.read(u32, cblc, o1_at) orelse return null;
            const o2 = Sfnt.read(u32, cblc, o2_at) orelse return null;
            if (o2 <= o1) return null;
            const start = image_off + o1;
            const end = image_off + o2;
            if (end > self.cbdt.len or start >= end) return null;
            return self.cbdt[start..end];
        }
        return null;
    }
};

test "noto color emoji grin" {
    const gpa = std.testing.allocator;
    const file = try @import("../testfonts.zig").load("Noto Color Emoji", .{});
    defer file.deinit(gpa);

    const font = ColorFont.parseAt(file.bytes, 0) orelse return error.InvalidFont;
    const gid = font.glyphIndex(0x1F600) orelse return error.GlyphNotFound;
    try std.testing.expect(font.hasBitmap(gid));
    const bmp = (try font.rasterize(gpa, gid, 16)) orelse return error.GlyphNotFound;
    defer gpa.free(bmp.pixels);
    try std.testing.expect(bmp.color);
    try std.testing.expect(bmp.width > 4);
    try std.testing.expect(bmp.height > 4);
    var color: usize = 0;
    var i: usize = 0;
    while (i + 3 < bmp.pixels.len) : (i += 4) {
        if (bmp.pixels[i + 3] < 32) continue;
        if (bmp.pixels[i] != bmp.pixels[i + 1] or bmp.pixels[i] != bmp.pixels[i + 2]) color += 1;
    }
    try std.testing.expect(color > 8);
}
