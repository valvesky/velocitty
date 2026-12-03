//! Type rasterizes TrueType fonts into a cached atlas: glyphs and metrics
//! for code points in a primary face, its styles and fallback faces
//! (outlines, CBDT and sbix color bitmaps).

const std = @import("std");
const assert = std.debug.assert;

pub const TrueType = @import("type/truetype.zig");
const Atlas = @import("type/atlas.zig").Atlas;
pub const Cache = @import("type/cache.zig");
const EastAsian = @import("unicode/eastasian.zig");
const TestFonts = @import("testfonts.zig");

pub const Error = TrueType.Error || error{AtlasFull};

pub const FontId = enum(u32) { _ };

pub const Style = packed struct {
    italic: bool = false,
    bold: bool = false,
};

pub const FaceOptions = struct {
    /// Member of a TrueType/OpenType collection (zero for a standalone sfnt).
    index: u32 = 0,
    style: Style = .{},
    /// A deferred color-emoji candidate is irrelevant to other glyph misses.
    emoji_only: bool = false,
};

pub const Options = struct {
    atlas_width: u32 = 1024,
    atlas_height: u32 = 1024,
    cache_capacity: u32 = 2048,
};

pub const Glyph = struct {
    font_id: FontId,
    glyph_id: u16,
    advance: f32,
    bearing_x: f32,
    bearing_y: f32,
    width: u16,
    height: u16,
    atlas_x: u16,
    atlas_y: u16,
    color: bool = false,
};

const GlyphKey = struct {
    font_id: u32,
    glyph_id: u32,
    size_px: u16,
    flags: u16,
};

const ascii_lo: u21 = 32;
const ascii_hi: u21 = 126;
const ascii_n = ascii_hi - ascii_lo + 1;

const Resolved = struct { id: FontId, gid: u16 };
const memo_n = 4096;
const MemoEntry = struct { key: u32, id: FontId, gid: u16 };
const memo_empty: MemoEntry = .{ .key = std.math.maxInt(u32), .id = @fromBackingInt(@intCast(0)), .gid = 0 };

pub const Face = struct {
    id: FontId,
    font: TrueType.Font,
    style: Style,
};

pub const GlyphStats = struct {
    hits: u64 = 0,
    misses: u64 = 0,
};

/// Font bytes and the face selected in them, owned: `free` releases them.
pub const Loaded = struct {
    bytes: []u8,
    /// Member of a TrueType/OpenType collection (zero for a standalone sfnt).
    index: u32 = 0,
    free: *const fn (std.mem.Allocator, []u8) void = freeAllocated,

    pub fn deinit(self: Loaded, gpa: std.mem.Allocator) void {
        self.free(gpa, self.bytes);
    }

    fn freeAllocated(gpa: std.mem.Allocator, bytes: []u8) void {
        gpa.free(bytes);
    }
};

/// Loads the face of family `name` in `style`; with `exact`, only that
/// family (no substitute).
pub const FontLoader = *const fn (std.mem.Allocator, std.Io, name: []const u8, style: Style, exact: bool) anyerror!Loaded;

/// What a terminal cell of this font is: its size and the baseline's
/// distance from the cell's top, in pixels.
pub const CellMetrics = struct { w: u32, h: u32, baseline: f32 };
const LazyFont = struct {
    name: []u8,
    io: std.Io,
    options: FaceOptions,
    exact: bool,
    loader: FontLoader,
    attempted: bool = false,
    id: ?FontId = null,
};

/// Loaded faces, fallback order, coverage atlas, and glyph LRU.
pub const Context = struct {
    allocator: std.mem.Allocator,
    faces: std.ArrayList(Face),
    lazy_fonts: std.ArrayList(LazyFont) = .empty,
    owned_fonts: std.ArrayList(Loaded) = .empty,
    primary: ?FontId,
    bold: ?FontId = null,
    italic: ?FontId = null,
    bold_italic: ?FontId = null,
    /// Outline coverage.
    atlas: Atlas(u8),
    /// Color bitmaps (AARRGGBB).
    color_atlas: Atlas(u32),
    cache: Cache.Lru(GlyphKey, Glyph),
    ascii: [ascii_n]?Glyph = @splat(null),
    replacement: ?Glyph = null,
    ascii_size: u16 = 0,
    stats: GlyphStats = .{},
    /// Direct-mapped codepoint+style -> resolved face/glyph memo (resolve() is slow for CFF fonts).
    resolve_memo: [memo_n]MemoEntry = @splat(memo_empty),

    pub fn init(allocator: std.mem.Allocator, options: Options) Error!Context {
        assert(options.atlas_width > 0);
        assert(options.atlas_height > 0);
        assert(options.cache_capacity > 0);
        var atlas = try Atlas(u8).init(allocator, options.atlas_width, options.atlas_height);
        errdefer atlas.deinit();
        var color_atlas = try Atlas(u32).init(allocator, options.atlas_width, options.atlas_height);
        errdefer color_atlas.deinit();
        const cache = try Cache.Lru(GlyphKey, Glyph).init(allocator, options.cache_capacity);
        return .{
            .allocator = allocator,
            .faces = .empty,
            .primary = null,
            .atlas = atlas,
            .color_atlas = color_atlas,
            .cache = cache,
        };
    }

    pub fn deinit(self: *Context) void {
        self.cache.deinit();
        self.atlas.deinit();
        self.color_atlas.deinit();
        self.faces.deinit(self.allocator);
        self.freeFonts();
        self.lazy_fonts.deinit(self.allocator);
        self.owned_fonts.deinit(self.allocator);
        self.* = undefined;
    }

    /// Drop every face and lazy font, freeing the owned font bytes; bytes
    /// given to `addFont` may be freed once this returns.
    pub fn clearFonts(self: *Context) void {
        self.faces.clearRetainingCapacity();
        self.freeFonts();
        self.primary = null;
        self.clearMemo();
        self.bold = null;
        self.italic = null;
        self.bold_italic = null;
        self.resetGlyphCaches();
        self.ascii_size = 0;
    }

    /// `bytes` must outlive this context. The first added face becomes primary.
    pub fn addFont(self: *Context, bytes: []const u8, options: FaceOptions) Error!FontId {
        const font = try TrueType.Font.openIndex(bytes, options.index);
        const id: FontId = @fromBackingInt(@intCast(@as(u32, @intCast(self.faces.items.len))));
        try self.faces.append(self.allocator, .{ .id = id, .font = font, .style = options.style });
        if (self.primary == null) self.primary = id;
        self.clearMemo();
        self.selectStyleFace(id, options.style);
        return id;
    }

    /// `addFont` that takes ownership of `loaded` (freed when fonts are
    /// cleared, also when adding fails).
    pub fn addOwnedFont(self: *Context, loaded: Loaded, options: FaceOptions) Error!FontId {
        errdefer loaded.deinit(self.allocator);
        try self.owned_fonts.ensureUnusedCapacity(self.allocator, 1);
        var opts = options;
        opts.index = loaded.index;
        const id = try self.addFont(loaded.bytes, opts);
        self.owned_fonts.appendAssumeCapacity(loaded);
        return id;
    }

    /// The cell of the primary face at `size_px`: as tall as its line
    /// (ascender to descender plus gap), as wide as its 'M'. Null without
    /// a usable primary face.
    pub fn cellMetrics(self: *Context, size_px: f32) ?CellMetrics {
        const m = self.metrics(size_px) catch return null;
        const g = self.glyph('M', size_px) catch return null;
        return .{
            .w = @max(1, @as(u32, @intFromFloat(@ceil(g.advance)))),
            .h = @max(1, @as(u32, @intFromFloat(@ceil(m.ascender - m.descender + m.line_gap)))),
            .baseline = @round(m.ascender),
        };
    }

    /// Free the lazy fonts' names and the owned font bytes (the primary's too).
    fn freeFonts(self: *Context) void {
        for (self.lazy_fonts.items) |font| self.allocator.free(font.name);
        for (self.owned_fonts.items) |font| font.deinit(self.allocator);
        self.lazy_fonts.clearRetainingCapacity();
        self.owned_fonts.clearRetainingCapacity();
    }

    /// Register discovery only. Font bytes are loaded on a style/glyph miss.
    /// The IO implementation must remain alive until this context is cleared.
    pub fn addLazyFont(self: *Context, io: std.Io, name: []const u8, options: FaceOptions, exact: bool, loader: FontLoader) Error!void {
        for (self.lazy_fonts.items) |font| {
            if (std.ascii.eqlIgnoreCase(font.name, name) and font.options.style == options.style and font.exact == exact) return;
        }
        const owned = try self.allocator.dupe(u8, name);
        errdefer self.allocator.free(owned);
        try self.lazy_fonts.append(self.allocator, .{ .name = owned, .io = io, .options = options, .exact = exact, .loader = loader });
        self.clearMemo();
    }

    fn loadLazyFont(self: *Context, index: usize) Error!?FontId {
        const candidate = &self.lazy_fonts.items[index];
        if (candidate.attempted) return candidate.id;
        const loaded = candidate.loader(self.allocator, candidate.io, candidate.name, candidate.options.style, candidate.exact) catch |err| {
            if (err == error.OutOfMemory) return error.OutOfMemory;
            candidate.attempted = true;
            return null;
        };
        const id = for (self.faces.items) |face| {
            if (face.font.index == loaded.index and std.mem.eql(u8, face.font.bytes, loaded.bytes)) {
                loaded.deinit(self.allocator);
                self.selectStyleFace(face.id, candidate.options.style);
                break face.id;
            }
        } else self.addOwnedFont(loaded, candidate.options) catch |err| {
            if (err == error.OutOfMemory) return err;
            candidate.attempted = true;
            return null;
        };
        candidate.attempted = true;
        candidate.id = id;
        return id;
    }

    /// Where the face for a bold or italic `style` is kept (null: regular).
    fn styleSlot(self: *Context, style: Style) ?*?FontId {
        if (style.bold and style.italic) return &self.bold_italic;
        if (style.bold) return &self.bold;
        if (style.italic) return &self.italic;
        return null;
    }

    fn selectStyleFace(self: *Context, id: FontId, style: Style) void {
        if (self.styleSlot(style)) |slot| slot.* = id;
    }

    /// Load the lazy fonts of `style`, or of the next style in its
    /// `styleFallbacks`, until one fills its slot.
    fn loadStyle(self: *Context, style: Style) Error!void {
        for (styleFallbacks(style)) |want| {
            const slot = self.styleSlot(want).?;
            if (slot.* != null) return;
            for (self.lazy_fonts.items, 0..) |font, i| {
                if (font.options.style == want) _ = try self.loadLazyFont(i);
            }
            if (slot.* != null) return;
        }
    }

    /// Rasterize printable ASCII into `ascii` at `ascii_size`.
    pub fn warmAscii(self: *Context) Error!void {
        if (self.primary == null or self.ascii_size == 0) return;
        var cp: u21 = ascii_lo;
        while (cp <= ascii_hi) : (cp += 1) {
            const slot = cp - ascii_lo;
            if (self.ascii[slot] != null) continue;
            self.ascii[slot] = try self.rasterize(cp, self.ascii_size, .{});
        }
    }

    pub fn clearAtlas(self: *Context) void {
        self.resetGlyphCaches();
        self.warmAscii() catch {};
    }

    fn clearMemo(self: *Context) void {
        self.resolve_memo = @splat(memo_empty);
    }

    fn resolveMemo(self: *Context, codepoint: u21, style: Style) Error!Resolved {
        const key: u32 = @as(u32, codepoint) | (@as(u32, styleFlags(style)) << 21);
        const slot = (key *% 0x9E3779B1) >> 20;
        const e = &self.resolve_memo[slot];
        if (e.key == key) return .{ .id = e.id, .gid = e.gid };
        const r = try self.resolve(codepoint, style);
        e.* = .{ .key = key, .id = r.id, .gid = r.gid };
        return r;
    }

    fn resetGlyphCaches(self: *Context) void {
        self.atlas.clear();
        self.color_atlas.clear();
        self.cache.clear();
        self.ascii = @splat(null);
        self.replacement = null;
    }

    pub fn metrics(self: *const Context, size_px: f32) Error!TrueType.Metrics {
        assert(size_px > 0);
        const id = self.primary orelse return error.InvalidFont;
        return self.faces.items[@backingInt(id)].font.metrics(size_px);
    }

    /// Hot-path lookup. No stats, no raster; hits refresh LRU.
    pub fn peekGlyph(self: *Context, codepoint: u21, size_px: f32) ?Glyph {
        return self.peekGlyphStyled(codepoint, size_px, .{});
    }

    /// The glyph from the caches, else rasterized (`glyphStyled`).
    pub fn glyphFor(self: *Context, codepoint: u21, size_px: f32, style: Style) ?Glyph {
        return self.peekGlyphStyled(codepoint, size_px, style) orelse (self.glyphStyled(codepoint, size_px, style) catch null);
    }

    pub fn peekGlyphStyled(self: *Context, codepoint: u21, size_px: f32, style: Style) ?Glyph {
        if (size_px <= 0) return null;
        const size_u: u16 = @intFromFloat(@max(1, @round(size_px)));
        if (size_u != self.ascii_size) return null;
        if (self.fixedSlot(codepoint, style)) |slot| return slot.*;
        const resolved = self.resolveMemo(codepoint, style) catch return null;
        if (self.cache.get(cacheKey(resolved, size_u, style))) |g| return g.*;
        return null;
    }

    /// The slot that keeps a regular printable ASCII or U+FFFD glyph at
    /// `ascii_size`, outside the LRU.
    fn fixedSlot(self: *Context, codepoint: u21, style: Style) ?*?Glyph {
        if (style.bold or style.italic) return null;
        if (codepoint >= ascii_lo and codepoint <= ascii_hi) return &self.ascii[codepoint - ascii_lo];
        if (codepoint == 0xFFFD) return &self.replacement;
        return null;
    }

    pub fn glyph(self: *Context, codepoint: u21, size_px: f32) Error!Glyph {
        return self.glyphStyled(codepoint, size_px, .{});
    }

    pub fn glyphStyled(self: *Context, codepoint: u21, size_px: f32, style: Style) Error!Glyph {
        assert(size_px > 0);
        const size_u: u16 = @intFromFloat(@max(1, @round(size_px)));
        if (size_u != self.ascii_size) {
            self.ascii = @splat(null);
            self.replacement = null;
            self.ascii_size = size_u;
            try self.warmAscii();
        }
        if (self.fixedSlot(codepoint, style)) |slot| {
            if (slot.*) |g| {
                self.stats.hits += 1;
                return g;
            }
            const g = try self.rasterize(codepoint, size_u, .{});
            slot.* = g;
            return g;
        }
        const resolved = try self.resolveMemo(codepoint, style);
        const key = cacheKey(resolved, size_u, style);
        if (self.cache.get(key)) |g| {
            self.stats.hits += 1;
            return g.*;
        }
        const g = try self.rasterizeAt(resolved.id, resolved.gid, size_u);
        self.cache.put(key, g);
        return g;
    }

    fn rasterize(self: *Context, codepoint: u21, size_u: u16, style: Style) Error!Glyph {
        const resolved = try self.resolve(codepoint, style);
        return self.rasterizeAt(resolved.id, resolved.gid, size_u);
    }

    fn rasterizeAt(self: *Context, id: FontId, gid: u16, size_u: u16) Error!Glyph {
        self.stats.misses += 1;
        const size: f32 = @floatFromInt(size_u);
        const face = self.faces.items[@backingInt(id)];
        const bmp = try face.font.rasterize(self.allocator, gid, size);
        defer self.allocator.free(bmp.pixels);
        return self.pack(id, gid, bmp);
    }

    fn styleFace(self: *Context, style: Style) ?FontId {
        for (styleFallbacks(style)) |want| {
            if (self.styleSlot(want).?.*) |id| return id;
        }
        return null;
    }

    fn drawableGlyph(self: *const Context, id: FontId, codepoint: u21) Error!?u16 {
        const face = self.faces.items[@backingInt(id)];
        const g = (try face.font.glyphIndex(codepoint)) orelse return null;
        if (g == 0) return null;
        const space = codepoint == 0x20 or codepoint == 0xA0 or
            (codepoint >= 0x2000 and codepoint <= 0x200A) or
            codepoint == 0x202F or codepoint == 0x205F or codepoint == 0x3000;
        if (!space and !face.font.hasDrawable(g)) return null;
        return g;
    }

    fn resolve(self: *Context, codepoint: u21, style: Style) Error!Resolved {
        const primary = self.primary orelse return error.InvalidFont;
        try self.loadStyle(style);
        if (self.styleFace(style)) |id| {
            if (try self.drawableGlyph(id, codepoint)) |g| return .{ .id = id, .gid = g };
        }
        if (try self.drawableGlyph(primary, codepoint)) |g| return .{ .id = primary, .gid = g };
        for (self.lazy_fonts.items, 0..) |font, i| {
            if (font.options.style.bold or font.options.style.italic or
                (font.options.emoji_only and !EastAsian.isEmoji(codepoint))) continue;
            if (try self.loadLazyFont(i)) |id| {
                if (try self.drawableGlyph(id, codepoint)) |g| return .{ .id = id, .gid = g };
            }
        }
        return .{ .id = primary, .gid = 0 };
    }

    fn pack(self: *Context, id: FontId, gid: u16, bmp: TrueType.Bitmap) Error!Glyph {
        if (bmp.width == 0 or bmp.height == 0) {
            return .{
                .font_id = id,
                .glyph_id = gid,
                .advance = bmp.advance,
                .bearing_x = @floatFromInt(bmp.bearing_x),
                .bearing_y = @floatFromInt(bmp.bearing_y),
                .width = 0,
                .height = 0,
                .atlas_x = 0,
                .atlas_y = 0,
            };
        }
        if (bmp.color) {
            const rect = self.color_atlas.pack(bmp.width, bmp.height) orelse blk: {
                self.resetGlyphCaches();
                break :blk self.color_atlas.pack(bmp.width, bmp.height) orelse return error.AtlasFull;
            };
            self.color_atlas.blit(rect, bmp.pixels);
            return .{
                .font_id = id,
                .glyph_id = gid,
                .advance = bmp.advance,
                .bearing_x = @floatFromInt(bmp.bearing_x),
                .bearing_y = @floatFromInt(bmp.bearing_y),
                .width = bmp.width,
                .height = bmp.height,
                .atlas_x = @intCast(rect.x),
                .atlas_y = @intCast(rect.y),
                .color = true,
            };
        }
        const rect = self.atlas.pack(bmp.width, bmp.height) orelse blk: {
            self.resetGlyphCaches();
            break :blk self.atlas.pack(bmp.width, bmp.height) orelse return error.AtlasFull;
        };
        self.atlas.blit(rect, bmp.pixels);
        return .{
            .font_id = id,
            .glyph_id = gid,
            .advance = bmp.advance,
            .bearing_x = @floatFromInt(bmp.bearing_x),
            .bearing_y = @floatFromInt(bmp.bearing_y),
            .width = bmp.width,
            .height = bmp.height,
            .atlas_x = @intCast(rect.x),
            .atlas_y = @intCast(rect.y),
        };
    }
};

/// The styles whose faces draw `style`, best first; regular text (and a
/// style none of these has a face for) uses the primary face.
fn styleFallbacks(style: Style) []const Style {
    if (style.bold and style.italic) return &.{ .{ .bold = true, .italic = true }, .{ .italic = true }, .{ .bold = true } };
    if (style.bold) return &.{.{ .bold = true }};
    if (style.italic) return &.{.{ .italic = true }};
    return &.{};
}

fn cacheKey(resolved: Resolved, size_u: u16, style: Style) GlyphKey {
    return .{ .font_id = @backingInt(resolved.id), .glyph_id = resolved.gid, .size_px = size_u, .flags = styleFlags(style) };
}

fn styleFlags(style: Style) u16 {
    var f: u16 = 0;
    if (style.bold) f |= 1;
    if (style.italic) f |= 2;
    return f;
}

test "context init and addFont" {
    const gpa = std.testing.allocator;
    var ctx = try Context.init(gpa, .{
        .atlas_width = 64,
        .atlas_height = 64,
        .cache_capacity = 8,
    });
    defer ctx.deinit();

    var bytes: [12]u8 = undefined;
    std.mem.writeInt(u32, bytes[0..4], 0x00010000, .big);
    std.mem.writeInt(u16, bytes[4..6], 0, .big);
    std.mem.writeInt(u16, bytes[6..8], 0, .big);
    std.mem.writeInt(u16, bytes[8..10], 0, .big);
    std.mem.writeInt(u16, bytes[10..12], 0, .big);

    try std.testing.expectError(error.InvalidFont, ctx.addFont(&bytes, .{}));
    try std.testing.expect(ctx.cellMetrics(16) == null);
}

test "glyph from system font" {
    const gpa = std.testing.allocator;
    const font = try TestFonts.load("DejaVu Sans Mono", .{});
    defer font.deinit(gpa);

    var ctx = try Context.init(gpa, .{
        .atlas_width = 256,
        .atlas_height = 256,
        .cache_capacity = 32,
    });
    defer ctx.deinit();
    _ = try ctx.addFont(font.bytes, .{ .index = font.index });
    const g = try ctx.glyph('A', 16);
    try std.testing.expect(g.advance > 0);
    try std.testing.expect(g.width > 0);
    try std.testing.expect(g.height > 0);
    var top: usize = 0;
    var bot: usize = 0;
    const mid = g.height / 2;
    var row: u16 = 0;
    while (row < g.height) : (row += 1) {
        var col: u16 = 0;
        while (col < g.width) : (col += 1) {
            const cover = ctx.atlas.pixels[@as(usize, g.atlas_y + row) * ctx.atlas.width + (g.atlas_x + col)];
            if (cover < 80) continue;
            if (row < mid) top += 1 else bot += 1;
        }
    }
    try std.testing.expect(bot > top);
    const again = try ctx.glyph('A', 16);
    try std.testing.expectEqual(g.atlas_x, again.atlas_x);
    try std.testing.expectEqual(g.atlas_y, again.atlas_y);

    ctx.clearAtlas();
    const hits_after_warm = ctx.stats.hits;
    const cached = try ctx.glyph('A', 16);
    try std.testing.expectEqual(hits_after_warm + 1, ctx.stats.hits);
    try std.testing.expect(cached.advance > 0);
    try std.testing.expect(cached.width > 0);
    try std.testing.expect(cached.height > 0);
}

test "color emoji glyph" {
    const gpa = std.testing.allocator;
    const font = try TestFonts.load("Noto Color Emoji", .{});
    defer font.deinit(gpa);

    var ctx = try Context.init(gpa, .{ .atlas_width = 256, .atlas_height = 256, .cache_capacity = 8 });
    defer ctx.deinit();
    _ = try ctx.addFont(font.bytes, .{ .index = font.index });
    const g = try ctx.glyph(0x1F600, 16);
    try std.testing.expect(g.color);
    try std.testing.expect(g.width > 4);
    try std.testing.expect(g.height > 4);
}

test "bold face is a different glyph" {
    const gpa = std.testing.allocator;
    const family = "DejaVu Sans Mono";
    const regular = try TestFonts.load(family, .{});
    defer regular.deinit(gpa);
    const bold = try TestFonts.load(family, .{ .bold = true });
    defer bold.deinit(gpa);
    const italic = try TestFonts.load(family, .{ .italic = true });
    defer italic.deinit(gpa);

    var ctx = try Context.init(gpa, .{ .atlas_width = 256, .atlas_height = 256, .cache_capacity = 16 });
    defer ctx.deinit();
    _ = try ctx.addFont(regular.bytes, .{ .index = regular.index });
    const a = try ctx.glyphStyled('A', 16, .{});
    var checked = false;
    for ([_]Style{ .{ .bold = true }, .{ .italic = true } }, [_]@TypeOf(bold){ bold, italic }) |style, styled| {
        // Fontconfig answers a missing style with the regular file.
        if (std.mem.eql(u8, styled.bytes, regular.bytes)) continue;
        _ = try ctx.addFont(styled.bytes, .{ .index = styled.index, .style = style });
        const b = try ctx.glyphStyled('A', 16, style);
        try std.testing.expect(b.width > 0);
        try std.testing.expect(!sameBitmap(&ctx, a, b));
        checked = true;
    }
    if (!checked) return error.SkipZigTest;
}

fn sameBitmap(ctx: *const Context, a: Glyph, b: Glyph) bool {
    if (a.width != b.width or a.height != b.height) return false;
    const w = ctx.atlas.width;
    for (0..a.height) |y| {
        const ra = ctx.atlas.pixels[(a.atlas_y + y) * w + a.atlas_x ..][0..a.width];
        const rb = ctx.atlas.pixels[(b.atlas_y + y) * w + b.atlas_x ..][0..b.width];
        if (!std.mem.eql(@TypeOf(ra[0]), ra, rb)) return false;
    }
    return true;
}
test "lazy font misses and styles load once and reset on reload" {
    const gpa = std.testing.allocator;
    const io = std.testing.io;
    const loaded = try TestFonts.load("DejaVu Sans Mono", .{});
    const bytes = loaded.bytes;
    defer loaded.deinit(gpa);
    const Loader = struct {
        var calls = [2]usize{ 0, 0 };
        var source: []const u8 = &.{};
        var index: u32 = 0;
        fn load(a: std.mem.Allocator, _: std.Io, name: []const u8, _: Style, _: bool) anyerror!Loaded {
            if (std.mem.eql(u8, name, "missing")) {
                calls[0] += 1;
                return error.InvalidFont;
            }
            calls[1] += 1;
            return .{ .bytes = try a.dupe(u8, source), .index = index };
        }
    };
    Loader.calls = .{ 0, 0 };
    Loader.source = bytes;
    Loader.index = loaded.index;
    var ctx = try Context.init(gpa, .{ .atlas_width = 256, .atlas_height = 256, .cache_capacity = 16 });
    defer ctx.deinit();
    _ = try ctx.addFont(bytes, .{ .index = loaded.index });
    try ctx.addLazyFont(io, "missing", .{}, true, Loader.load);
    try ctx.addLazyFont(io, "missing", .{}, true, Loader.load);
    try ctx.addLazyFont(io, "style", .{ .style = .{ .bold = true } }, false, Loader.load);
    try std.testing.expectEqual(@as(usize, 2), ctx.lazy_fonts.items.len);
    _ = try ctx.glyph('A', 16); // Includes ASCII warmup and valid blank space.
    try std.testing.expectEqualSlices(usize, &.{ 0, 0 }, &Loader.calls);
    _ = try ctx.glyph(0x10FFFF, 16);
    _ = try ctx.glyph(0x10FFFE, 16);
    try std.testing.expectEqualSlices(usize, &.{ 1, 0 }, &Loader.calls);
    _ = try ctx.glyphStyled('A', 16, .{ .bold = true });
    _ = try ctx.glyphStyled('B', 16, .{ .bold = true });
    try std.testing.expectEqualSlices(usize, &.{ 1, 1 }, &Loader.calls);
    try std.testing.expectEqual(@as(usize, 1), ctx.faces.items.len); // Duplicate font bytes freed.
    ctx.clearFonts();
    try std.testing.expectEqual(@as(usize, 0), ctx.lazy_fonts.items.len);
    _ = try ctx.addFont(bytes, .{ .index = loaded.index });
    try ctx.addLazyFont(io, "missing", .{}, true, Loader.load);
    _ = try ctx.glyph(0x10FFFF, 16);
    try std.testing.expectEqual(@as(usize, 2), Loader.calls[0]);
}

test "an owned primary font keeps the selected collection member" {
    const a = std.testing.allocator;
    var ctx = try Context.init(a, .{});
    defer ctx.deinit();
    _ = try ctx.addOwnedFont(.{ .bytes = try a.dupe(u8, &TrueType.testing.collection), .index = 1 }, .{});
    try std.testing.expectEqual(@as(u16, 2000), (try ctx.metrics(16)).units_per_em);
}

test "lazy font identity includes the collection member" {
    const Loader = struct {
        fn load(a: std.mem.Allocator, _: std.Io, _: []const u8, _: Style, _: bool) anyerror!Loaded {
            return .{ .bytes = try a.dupe(u8, &TrueType.testing.collection), .index = 1 };
        }
    };
    const a = std.testing.allocator;
    var ctx = try Context.init(a, .{ .atlas_width = 16, .atlas_height = 16, .cache_capacity = 4 });
    defer ctx.deinit();
    const primary = try ctx.addFont(&TrueType.testing.collection, .{});
    try ctx.addLazyFont(std.testing.io, "second member", .{}, true, Loader.load);
    try ctx.addLazyFont(std.testing.io, "same second member", .{}, true, Loader.load);
    const second = (try ctx.loadLazyFont(0)).?;
    try std.testing.expect(second != primary);
    try std.testing.expectEqual(@as(usize, 2), ctx.faces.items.len);
    try std.testing.expectEqual(@as(u16, 1000), ctx.faces.items[@backingInt(primary)].font.metrics(16).units_per_em);
    try std.testing.expectEqual(@as(u16, 2000), ctx.faces.items[@backingInt(second)].font.metrics(16).units_per_em);
    try std.testing.expectEqual(second, (try ctx.loadLazyFont(1)).?);
    try std.testing.expectEqual(@as(usize, 2), ctx.faces.items.len);
    try std.testing.expectEqual(@as(usize, 1), ctx.owned_fonts.items.len);
}

test "sbix fonts populate the RGBA glyph cache" {
    const bytes = @import("type/sbix.zig").testing.font();
    var ctx = try Context.init(std.testing.allocator, .{});
    defer ctx.deinit();
    const id = try ctx.addFont(&bytes, .{});
    const glyph_value = try ctx.glyph(0x1f600, 16);
    try std.testing.expectEqual(id, glyph_value.font_id);
    try std.testing.expect(glyph_value.color);
    try std.testing.expectEqual(@as(u16, 2), glyph_value.width);
    const at = @as(usize, glyph_value.atlas_y) * ctx.color_atlas.width + glyph_value.atlas_x;
    try std.testing.expectEqual(@as(u32, 0x80c8140a), ctx.color_atlas.pixels[at]);
    try std.testing.expect(ctx.peekGlyph(0x1f600, 16).?.color);
}
