//! CPU framebuffer.

const std = @import("std");
const assert = std.debug.assert;
const Term = @import("vt.zig");
const Type = @import("type.zig");
const Box = @import("draw/box.zig");
const Select = @import("select.zig");
const Debug = @import("debug.zig");
const Grapheme = @import("type/grapheme.zig");
const Kitty = @import("kitty.zig");
const Link = @import("link.zig");

/// The glyph to draw for a cluster's first code point: Hangul L V (T)
/// jamo and LV + T compose into their precomposed syllable (the fonts have
/// no shaping here); everything else is its first code point.
fn clusterBase(cps: []const u32) u21 {
    const first: u21 = @intCast(cps[0]);
    if (cps.len >= 2) {
        const second = cps[1];
        const third: u32 = if (cps.len >= 3) cps[2] else 0;
        const t: u32 = if (third > 0x11A7 and third <= 0x11C2) third - 0x11A7 else 0;
        if (first >= 0x1100 and first <= 0x1112 and second >= 0x1161 and second <= 0x1175) {
            return @intCast(0xAC00 + (@as(u32, first) - 0x1100) * 588 + (second - 0x1161) * 28 + t);
        }
        if (first >= 0xAC00 and first <= 0xD7A3 and (first - 0xAC00) % 28 == 0 and second > 0x11A7 and second <= 0x11C2) {
            return @intCast(first + (second - 0x11A7));
        }
    }
    return first;
}

/// A code point after a cluster's base that has ink of its own: marks and
/// spacing marks, not joiners, selectors, tags or jamo already composed.
fn drawnMark(cp: u21) bool {
    if (cp == 0x200C or cp == 0x200D) return false;
    if (cp >= 0xFE00 and cp <= 0xFE0F) return false;
    if (cp >= 0xE0000) return false;
    if (cp >= 0x1160 and cp <= 0x11FF) return false;
    return switch (Grapheme.props(cp).class) {
        .extend, .extend_incb, .extend_linker, .spacing_mark, .linker_spacing => true,
        else => false,
    };
}

/// A cluster cell (kept off the single-codepoint path): its base glyph
/// (`clusterBase`), then, unless that is a color emoji (no shaping: an
/// emoji ZWJ sequence, flag or modifier sequence shows its first emoji),
/// its marks. A mark drawn left of its origin goes after the base, as fonts
/// design them; one drawn right of it sits on the cell; spacing marks
/// follow the base.
noinline fn drawCluster(self: *Frame, cps: []const u32, st: Term.Style, x0: u32, y0: u32, cell_w: u32, cell_h: u32, type_ctx: ?*Type.Context, size: f32, baseline: f32, fg: u32, bg: u32, clip: Clip) void {
    const base = clusterBase(cps);
    if (base >= 0x80 and Box.paint(self.pixels, self.width, self.height, @intCast(x0), @intCast(y0), cell_w, cell_h, fg, bg, .{ .x0 = clip.x0, .y0 = clip.y0, .x1 = clip.x1, .y1 = clip.y1 }, base, st.attrs.bold)) return;
    const ctx = type_ctx orelse {
        // No fonts: the box `blitLine` draws for any character.
        if (clip.y0 <= @as(i32, @intCast(y0)) and clip.y1 >= @as(i32, @intCast(y0 + cell_h)) and cell_w > 2 and cell_h > 2) {
            var y: u32 = 1;
            while (y + 1 < cell_h) : (y += 1) @memset(self.pixels[(y0 + y) * self.width + x0 + 1 ..][0 .. cell_w - 2], fg);
        }
        return;
    };
    const face = Type.Style{ .bold = st.attrs.bold, .italic = st.attrs.italic };
    const fx0: f32 = @floatFromInt(x0);
    const first = ctx.peekGlyphStyled(base, size, face) orelse (ctx.ensureGlyphStyled(base, size, face) catch return);
    const oy0: i32 = @intFromFloat(@round(@as(f32, @floatFromInt(y0)) + baseline - first.bearing_y));
    const ox0: i32 = @intFromFloat(@round(fx0 + first.bearing_x));
    if (first.color) {
        blitColorGlyph(self, first, ctx.color_atlas.pixels, ctx.color_atlas.width, ox0, oy0, clip);
        return;
    }
    if (base != ' ') @call(.never_inline, blitGlyph, .{ self, first, ctx.atlas.pixels, ctx.atlas.width, ox0, oy0, fg, bg, clip });
    var pen = fx0 + first.advance;
    for (cps[1..]) |v| {
        const cp: u21 = @intCast(v);
        if (!drawnMark(cp)) continue;
        const glyph = ctx.peekGlyphStyled(cp, size, face) orelse (ctx.ensureGlyphStyled(cp, size, face) catch continue);
        if (glyph.color) continue;
        const spacing = Grapheme.props(cp).width != 0;
        const origin = if (spacing or glyph.bearing_x < 0) pen else fx0;
        const ox: i32 = @intFromFloat(@round(origin + glyph.bearing_x));
        const oy: i32 = @intFromFloat(@round(@as(f32, @floatFromInt(y0)) + baseline - glyph.bearing_y));
        @call(.never_inline, blitGlyph, .{ self, glyph, ctx.atlas.pixels, ctx.atlas.width, ox, oy, fg, bg, clip });
        if (spacing) pen += glyph.advance;
    }
}

const vec_len = std.simd.suggestVectorLength(u32) orelse 4;

const Clip = struct {
    x0: i32,
    y0: i32,
    x1: i32,
    y1: i32,
};

/// Per-row paint bookkeeping is stack/inline arrays; taller grids repaint fully.
const max_rows = 512;

pub const Frame = struct {
    allocator: std.mem.Allocator,
    width: u32,
    height: u32,
    pixels: []u32,
    prev: []Term.Cell = &.{},
    /// Style table and generation the snapshot's ids belong to: ids are
    /// only comparable within one generation (`Term.Styles`).
    prev_styles: ?*const Term.Styles = null,
    prev_gen: u32 = 0,
    prev_reverse: bool = false,
    prev_cols: u16 = 0,
    prev_rows: u16 = 0,
    prev_cursor: Term.Cursor = .{},
    prev_cursor_on: bool = false,
    prev_cursor_style: Term.CursorStyle = .block,
    dirty_y: u32 = 0,
    dirty_h: u32 = 0,
    dirty_full: bool = true,
    last_fill_ns: u64 = 0,
    last_glyph_ns: u64 = 0,
    prev_sel: Select.State = .{},
    /// Rows that held kitty/sixel pixels last frame; repainted when the
    /// placements change.
    prev_img_rows: [max_rows]bool = @splat(false),
    /// `Link.Set.rowSig` per row as last painted.
    prev_link_rows: [max_rows]u32 = @splat(0),
    /// The URLs last painted, carried into the next frame (`Link.update`).
    prev_links: Link.Set = .{},
    /// `viewRowWrapped` per row as last painted.
    prev_wraps: [max_rows]bool = @splat(false),
    /// Last frame's placement signature, screen and image base line: while
    /// they match (base moving only with the detected pixel scroll), image
    /// pixels in the framebuffer are current and rows repaint only for text.
    prev_img_sig: u64 = 0,
    prev_img_which: u1 = 0,
    prev_img_base: i64 = 0,

    pub fn init(allocator: std.mem.Allocator, width: u32, height: u32) std.mem.Allocator.Error!Frame {
        assert(width > 0);
        assert(height > 0);
        const pixels = try allocator.alloc(u32, width * height);
        return .{
            .allocator = allocator,
            .width = width,
            .height = height,
            .pixels = pixels,
        };
    }

    pub fn deinit(self: *Frame) void {
        if (self.prev.len != 0) self.allocator.free(self.prev);
        self.allocator.free(self.pixels);
        self.* = undefined;
    }

    pub fn resize(self: *Frame, width: u32, height: u32) std.mem.Allocator.Error!void {
        assert(width > 0);
        assert(height > 0);
        if (width == self.width and height == self.height) return;
        self.pixels = try self.allocator.realloc(self.pixels, width * height);
        self.width = width;
        self.height = height;
        self.forgetPrev();
        self.dirty_full = true;
        self.dirty_y = 0;
        self.dirty_h = height;
    }

    pub fn damaged(self: *const Frame) bool {
        return self.dirty_full or self.dirty_h != 0;
    }

    /// Drop the retained cell snapshot so the next `render` paints every line.
    pub fn invalidate(self: *Frame) void {
        self.prev_rows = 0;
        self.dirty_full = true;
        self.dirty_y = 0;
        self.dirty_h = self.height;
    }

    pub fn pack(color: Term.Color) u32 {
        return (@as(u32, color.a) << 24) |
            (@as(u32, color.r) << 16) |
            (@as(u32, color.g) << 8) |
            color.b;
    }

    pub fn render(self: *Frame, screen: *const Term.Screen, cell_w: u32, cell_h: u32, type_ctx: ?*Type.Context, size_px: f32) void {
        self.renderSel(screen, cell_w, cell_h, type_ctx, size_px, .{});
    }

    pub fn renderSel(self: *Frame, screen: *const Term.Screen, cell_w: u32, cell_h: u32, type_ctx: ?*Type.Context, size_px: f32, sel: Select.State) void {
        assert(cell_w > 0);
        assert(cell_h > 0);
        assert(self.width == @as(u32, screen.cols) * cell_w);
        assert(self.height == @as(u32, screen.rows) * cell_h);
        assert(size_px > 0);
        const size: f32 = size_px;
        var baseline: f32 = @round(size * 0.8);
        if (type_ctx) |ctx| {
            if (ctx.metrics(size)) |m| {
                baseline = @round(m.ascender);
            } else |_| {}
        }

        const cols = screen.cols;
        const rows = screen.rows;
        if (self.prev_styles != screen.styles or self.prev_gen != screen.styles.gen or self.prev_reverse != screen.flags.reverse) {
            // Cell ids do not capture recoloring or global reverse video.
            self.prev_rows = 0;
            self.prev_styles = screen.styles;
            self.prev_gen = screen.styles.gen;
            self.prev_reverse = screen.flags.reverse;
        }
        const have_prev = self.ensurePrev(cols, rows);
        const cur_on = screen.cursorVisible() and screen.scrollOffset() == 0;
        var cur = screen.cursor();
        if (cur.row >= rows) cur.row = rows - 1;
        if (cur.col >= cols) cur.col = cols - 1;
        const style = screen.cursorStyle();
        const style_changed = style != self.prev_cursor_style;

        self.dirty_full = false;
        self.dirty_y = 0;
        self.dirty_h = 0;

        // Images are blitted over text, clipped to each repainted run. Rows
        // they cover now or covered last frame are forced only when the
        // placements changed; otherwise the framebuffer already holds them.
        var img_rows: [max_rows]bool = @splat(false);
        imageRows(screen, cell_w, cell_h, rows, &img_rows);
        const img_which: u1 = if (screen.altScreen()) 1 else 0;
        const img_base = screen.imageBase();
        const img_sig = imageSignature(screen, img_which, cell_w, cell_h);
        var scroll: i32 = 0;
        if (have_prev and mayHaveScrolled(screen, rows)) {
            scroll = scrollDelta(screen, self.prev, cols, rows);
        }
        const img_changed = !have_prev or img_sig != self.prev_img_sig or
            img_which != self.prev_img_which or img_base - self.prev_img_base != scroll;
        // Rows a scroll exposes keep stale pixels (possibly image pixels)
        // and stale snapshot cells; repaint them while images exist.
        const exposed: u16 = if (img_sig != 0) @intCast(@min(@abs(scroll), rows)) else 0;
        const exposed_lo: u16 = if (scroll > 0) rows - exposed else 0;
        const exposed_hi: u16 = if (scroll > 0) rows else exposed;
        // Where the erased cursor's row lands after the shift. Inverting it
        // back is exact only over text: over an image (drawn above the
        // cursor) it corrupts pixels, so that row is always repainted.
        var erased_row: i32 = -1;
        if (scroll != 0 and self.prev_cursor_on) {
            var pc = self.prev_cursor;
            if (pc.row >= rows) pc.row = rows - 1;
            if (pc.col >= cols) pc.col = cols - 1;
            paintCursor(self, pc.col, pc.row, cell_w, cell_h, self.prev_cursor_style);
            erased_row = @as(i32, pc.row) - scroll;
        }
        if (scroll != 0) {
            const dir: Shift = if (scroll > 0) .up else .down;
            const n: u16 = @intCast(@abs(scroll));
            shiftPixels(self, @as(u32, n) * cell_h, dir);
            shiftPrev(self, cols, rows, n, dir);
            shiftRows(bool, &self.prev_img_rows, n, dir);
            shiftRows(u32, &self.prev_link_rows, n, dir);
            shiftRows(bool, &self.prev_wraps, n, dir);
            self.dirty_full = true;
        }

        const use_bits = have_prev and screen.scrollOffset() == 0 and scroll == 0;
        // Rows whose cells differ from what was painted there (the snapshot
        // has moved with the scroll): they repaint and their links rescan.
        const tracked = rows <= max_rows;
        var changed: [max_rows]bool = @splat(true);
        var wraps: [max_rows]bool = @splat(false);
        if (tracked) {
            const g = screen.gridConst();
            var i: u16 = 0;
            while (i < rows) : (i += 1) {
                wraps[i] = g.viewRowWrapped(i);
                if (use_bits and !screen.lineDirty(i)) {
                    changed[i] = false;
                } else if (have_prev and rowEql(screen.rowCells(i), self.prevRow(i, cols))) {
                    changed[i] = false;
                }
            }
        }
        // Detected URLs are underlined. Last frame's spans carry over; only
        // logical lines with a changed row (or a changed wrap flag, which
        // regroups rows) are rescanned. A row repaints when its underlined
        // columns change, which an edit on a neighboring row can cause.
        var links: Link.Set = .{};
        var link_rows: [max_rows]u32 = @splat(0);
        if (tracked and have_prev) {
            var dirty = changed;
            for (0..rows) |i| {
                if (wraps[i] == self.prev_wraps[i]) continue;
                dirty[i] = true;
                if (i + 1 < rows) dirty[i + 1] = true;
            }
            Link.update(screen, &self.prev_links, scroll, dirty[0..rows], &links);
        } else {
            Link.scan(screen, &links);
        }
        links.rowSigs(cols, link_rows[0..@min(rows, max_rows)]);
        var paint_buf: [max_rows]bool = @splat(false);
        const overlay_on = Debug.live and screen.debug_overlay.any();
        const paint_all = rows > max_rows or overlay_on;
        var r: u16 = 0;
        while (r < rows) : (r += 1) {
            const cursor_row = mustPaintCursorRow(r, self.prev_cursor, self.prev_cursor_on, cur, cur_on) or
                (style_changed and (r == cur.row or r == self.prev_cursor.row)) or
                (scroll != 0 and cur_on and r == cur.row) or
                @as(i32, r) == erased_row;
            const shifted_row = @as(i32, r) + scroll;
            const shifted_sel = scroll != 0 and shifted_row >= 0 and shifted_row < rows and
                self.prev_sel.coversRow(@intCast(shifted_row), cols);
            const sel_row = sel.coversRow(r, cols) or self.prev_sel.coversRow(r, cols) or shifted_sel;
            const img_row = (r >= exposed_lo and r < exposed_hi) or
                (img_changed and r < max_rows and (img_rows[r] or self.prev_img_rows[r]));
            const link_row = r < max_rows and link_rows[r] != self.prev_link_rows[r];
            var need = true;
            // `!paint_all` implies `tracked`.
            if (!paint_all and !cursor_row and !sel_row and !img_row and !link_row and !changed[r]) need = false;
            if (!paint_all) paint_buf[r] = need;
        }

        const Run = struct { start: u16, end: u16 };
        var run_buf: [256]Run = undefined;
        var nruns: u16 = 0;
        r = 0;
        while (r < rows) {
            const need = paint_all or paint_buf[r];
            if (!need) {
                r += 1;
                continue;
            }
            const start = r;
            r += 1;
            while (r < rows and (paint_all or paint_buf[r])) : (r += 1) {}
            if (nruns == run_buf.len) {
                nruns = 1;
                run_buf[0] = .{ .start = 0, .end = rows };
                break;
            }
            run_buf[nruns] = .{ .start = start, .end = r };
            nruns += 1;
        }

        var fill_ns: u64 = 0;
        var glyph_ns: u64 = 0;
        var ri: u16 = 0;
        while (ri < nruns) : (ri += 1) {
            const run = run_buf[ri];
            const y0 = @as(u32, run.start) * cell_h;
            const tf0 = nowNs();
            fillRun(self, screen, run.start, run.end, cell_w, cell_h, sel);
            fill_ns += @intCast(nowNs() - tf0);
            const clip = Clip{
                .x0 = 0,
                .y0 = @intCast(y0),
                .x1 = @intCast(self.width),
                .y1 = @intCast(@as(u32, run.end) * cell_h),
            };
            const tg0 = nowNs();
            var gr: i32 = @as(i32, run.start) - 1;
            const gr_last: i32 = run.end;
            while (gr <= gr_last) : (gr += 1) {
                if (gr < 0 or gr >= rows) continue;
                const rr: u16 = @intCast(gr);
                const line = screen.rowCells(rr);
                blitLine(self, screen, line, rr, 0, @intCast(line.len), cell_w, cell_h, type_ctx, size, baseline, clip, sel, &links);
            }
            var rr: u16 = run.start;
            while (rr < run.end) : (rr += 1) {
                if (self.prev.len == @as(usize, cols) * rows) {
                    @memcpy(self.prevRowMut(rr, cols), screen.rowCells(rr));
                }
            }
            if (cur_on and cur.row >= run.start and cur.row < run.end) {
                paintCursor(self, cur.col, cur.row, cell_w, cell_h, style);
            }
            if (img_sig != 0) blitKitty(self, screen, cell_w, cell_h, y0, @as(u32, run.end) * cell_h);
            glyph_ns += @intCast(nowNs() - tg0);
        }
        if (overlay_on) {
            paintDebugOverlay(self, screen, cell_w, cell_h, cur);
            self.dirty_full = true;
            self.dirty_y = 0;
            self.dirty_h = self.height;
        }
        self.last_fill_ns = fill_ns;
        self.last_glyph_ns = glyph_ns;
        self.prev_cursor = cur;
        self.prev_cursor_on = cur_on;
        self.prev_cursor_style = style;
        self.prev_sel = sel;
        self.prev_img_rows = img_rows;
        self.prev_link_rows = link_rows;
        self.prev_links = links;
        self.prev_wraps = wraps;
        self.prev_img_sig = img_sig;
        self.prev_img_which = img_which;
        self.prev_img_base = img_base;
        if (self.dirty_h == self.height) self.dirty_full = true;
    }

    fn forgetPrev(self: *Frame) void {
        if (self.prev.len != 0) {
            self.allocator.free(self.prev);
            self.prev = &.{};
        }
        self.prev_cols = 0;
        self.prev_rows = 0;
        self.prev_cursor_on = false;
        self.prev_cursor_style = .block;
        self.prev_sel = .{};
    }

    fn ensurePrev(self: *Frame, cols: u16, rows: u16) bool {
        const n = @as(usize, cols) * rows;
        if (self.prev.len == n and self.prev_cols == cols and self.prev_rows == rows) return true;
        if (self.prev.len == n) {
            self.prev_cols = cols;
            self.prev_rows = rows;
            return false;
        }
        self.forgetPrev();
        self.prev = self.allocator.alloc(Term.Cell, n) catch return false;
        self.prev_cols = cols;
        self.prev_rows = rows;
        return false;
    }

    fn prevRow(self: *const Frame, row: u16, cols: u16) []const Term.Cell {
        const off = @as(usize, row) * cols;
        return self.prev[off .. off + cols];
    }

    fn prevRowMut(self: *Frame, row: u16, cols: u16) []Term.Cell {
        const off = @as(usize, row) * cols;
        return self.prev[off .. off + cols];
    }
};

fn fillRun(
    self: *Frame,
    screen: *const Term.Screen,
    start: u16,
    end: u16,
    cell_w: u32,
    cell_h: u32,
    sel: Select.State,
) void {
    const y0 = @as(u32, start) * cell_h;
    const uniform = if (sel.overlapsRows(start, end, screen.cols)) null else runUniformBg(screen, start, end);
    if (uniform) |bg| {
        fillRect(self, 0, y0, self.width, @as(u32, end - start) * cell_h, bg);
    } else {
        var rr: u16 = start;
        while (rr < end) : (rr += 1) {
            paintBg(self, screen, screen.rowCells(rr), rr, cell_w, cell_h, sel, screen.cols);
        }
    }
    var rr: u16 = start;
    while (rr < end) : (rr += 1) markDirtyStrip(self, rr, cell_h);
}

fn runUniformBg(screen: *const Term.Screen, start: u16, end: u16) ?u32 {
    if (start >= end) return null;
    const first = screen.rowCells(start);
    if (first.len == 0) return null;
    const rev = screen.flags.reverse;
    const styles = screen.styles;
    var id = first[0].style;
    const bg = packColor(effectiveBg(styles.get(id), rev));
    var r = start;
    while (r < end) : (r += 1) {
        for (screen.rowCells(r)) |cell| {
            if (cell.style == id) continue;
            if (packColor(effectiveBg(styles.of(cell), rev)) != bg) return null;
            id = cell.style;
        }
    }
    return bg;
}

fn mustPaintCursorRow(
    row: u16,
    prev: Term.Cursor,
    prev_on: bool,
    cur: Term.Cursor,
    cur_on: bool,
) bool {
    const was = prev_on and prev.row == row;
    const now = cur_on and cur.row == row;
    if (!was and !now) return false;
    if (was and now and prev.col == cur.col) return false;
    return true;
}

fn rowEql(a: []const Term.Cell, b: []const Term.Cell) bool {
    if (a.len != b.len) return false;
    return std.mem.eql(u8, std.mem.sliceAsBytes(a), std.mem.sliceAsBytes(b));
}

/// Scroll search compares rows; skip it unless most lines changed (a scroll
/// marks every line). History views have no dirty bits, so always search.
fn mayHaveScrolled(screen: *const Term.Screen, rows: u16) bool {
    if (screen.scrollOffset() != 0) return true;
    var dirty: u16 = 0;
    var r: u16 = 0;
    while (r < rows) : (r += 1) {
        if (screen.lineDirty(r)) dirty += 1;
    }
    return dirty * 2 >= rows;
}

const max_scroll_tries = 4;

/// Rows the content moved since `prev`: positive up (index), negative down.
/// Any shift is safe (rows that still differ are repainted), so pick the one
/// that matches the most rows, if it beats not shifting. Only offsets whose
/// edge row matches are scored, a few per direction, so repeated (blank)
/// rows stay cheap.
fn scrollDelta(screen: *const Term.Screen, prev: []const Term.Cell, cols: u16, rows: u16) i32 {
    if (rows < 2 or prev.len != @as(usize, cols) * rows) return 0;
    const last = rows - 1;
    var best: i32 = 0;
    var best_hits = shiftedHits(screen, prev, cols, rows, 0, .up, 0);
    for ([_]Shift{ .up, .down }) |dir| {
        const edge: u16 = if (dir == .up) 0 else last;
        var tries: u32 = 0;
        var k: u16 = 1;
        while (k < rows and tries < max_scroll_tries) : (k += 1) {
            const p: u16 = if (dir == .up) k else last - k;
            if (!rowEql(screen.rowCells(edge), prev[@as(usize, p) * cols ..][0..cols])) continue;
            tries += 1;
            const hits = shiftedHits(screen, prev, cols, rows, k, dir, best_hits);
            if (hits > best_hits) {
                best_hits = hits;
                best = if (dir == .up) k else -@as(i32, k);
                // Every overlapping row matches: nothing can do better.
                if (hits == rows - k) return best;
            }
        }
    }
    return best;
}

/// Rows of `screen` equal to `prev` shifted by `k` in `dir`. Stops early
/// (returning <= `beat`) once the remaining rows cannot exceed `beat`.
fn shiftedHits(screen: *const Term.Screen, prev: []const Term.Cell, cols: u16, rows: u16, k: u16, dir: Shift, beat: u32) u32 {
    var hits: u32 = 0;
    var r: u16 = 0;
    while (r + k < rows) : (r += 1) {
        if (hits + (rows - k - r) <= beat) return hits;
        const s = if (dir == .up) r else r + k;
        const p = if (dir == .up) r + k else r;
        if (rowEql(screen.rowCells(s), prev[@as(usize, p) * cols ..][0..cols])) hits += 1;
    }
    return hits;
}

const Shift = enum { up, down };

fn shiftPixels(self: *Frame, px_rows: u32, dir: Shift) void {
    const strip = px_rows * self.width;
    if (strip == 0 or self.pixels.len <= strip) return;
    const n = self.pixels.len - strip;
    switch (dir) {
        .up => std.mem.copyForwards(u32, self.pixels[0..n], self.pixels[strip .. strip + n]),
        .down => std.mem.copyBackwards(u32, self.pixels[strip .. strip + n], self.pixels[0..n]),
    }
}

fn shiftPrev(self: *Frame, cols: u16, rows: u16, k: u16, dir: Shift) void {
    if (k >= rows) return;
    const off = @as(usize, cols) * k;
    const n = @as(usize, cols) * (rows - k);
    switch (dir) {
        .up => std.mem.copyForwards(Term.Cell, self.prev[0..n], self.prev[off .. off + n]),
        .down => std.mem.copyBackwards(Term.Cell, self.prev[off .. off + n], self.prev[0..n]),
    }
}

fn markDirtyStrip(self: *Frame, row: u16, cell_h: u32) void {
    const y = @as(u32, row) * cell_h;
    const h = cell_h;
    if (self.dirty_h == 0) {
        self.dirty_y = y;
        self.dirty_h = h;
        return;
    }
    const y1 = @max(self.dirty_y + self.dirty_h, y + h);
    const y0 = @min(self.dirty_y, y);
    self.dirty_y = y0;
    self.dirty_h = y1 - y0;
}

fn effectiveBg(st: Term.Style, reverse: bool) Term.Color {
    const inv = st.attrs.inverse != reverse;
    return if (inv) st.fg else st.bg;
}

fn effectiveFg(st: Term.Style, reverse: bool) Term.Color {
    var fg = st.fg;
    var bg = st.bg;
    if (st.attrs.inverse != reverse) {
        const tmp = fg;
        fg = bg;
        bg = tmp;
    }
    if (st.attrs.dim) {
        fg = .{ .r = fg.r / 2, .g = fg.g / 2, .b = fg.b / 2, .a = fg.a };
    }
    return fg;
}

fn paintBg(self: *Frame, screen: *const Term.Screen, line: []const Term.Cell, row: u16, cell_w: u32, cell_h: u32, sel: Select.State, cols: u16) void {
    paintBgSpan(self, screen, line, row, 0, @intCast(line.len), cell_w, cell_h, sel, cols);
}

fn paintBgSpan(self: *Frame, screen: *const Term.Screen, line: []const Term.Cell, row: u16, col0: u16, col1: u16, cell_w: u32, cell_h: u32, sel: Select.State, cols: u16) void {
    const y0 = @as(u32, row) * cell_h;
    const last: u16 = @intCast(@min(@as(usize, col1), line.len));
    var c = col0;
    const styles = screen.styles;
    while (c < last) {
        const in_sel = sel.contains(c, row, cols);
        const bg = packColor(paintColors(screen, styles.of(line[c]), in_sel).bg);
        var n: u16 = 1;
        while (c + n < last) : (n += 1) {
            const next_sel = sel.contains(c + n, row, cols);
            // Same style and selection state: same color, no lookup.
            if (line[c + n].style == line[c].style and next_sel == in_sel) continue;
            if (packColor(paintColors(screen, styles.of(line[c + n]), next_sel).bg) != bg) break;
        }
        fillRect(self, @as(u32, c) * cell_w, y0, @as(u32, n) * cell_w, cell_h, bg);
        c += n;
    }
}

fn paintColors(screen: *const Term.Screen, st: Term.Style, selected: bool) struct { fg: Term.Color, bg: Term.Color } {
    const rev = screen.flags.reverse;
    var fg = effectiveFg(st, rev);
    var bg = effectiveBg(st, rev);
    if (selected) {
        if (screen.have_sel_fg or screen.have_sel_bg) {
            if (screen.have_sel_fg) fg = screen.sel_fg;
            if (screen.have_sel_bg) bg = screen.sel_bg;
        } else {
            const tmp = fg;
            fg = bg;
            bg = tmp;
        }
    }
    return .{ .fg = fg, .bg = bg };
}

fn packColor(color: Term.Color) u32 {
    return Frame.pack(color);
}

fn blitLine(
    self: *Frame,
    screen: *const Term.Screen,
    line: []const Term.Cell,
    row: u16,
    col0: u16,
    col1: u16,
    cell_w: u32,
    cell_h: u32,
    type_ctx: ?*Type.Context,
    size: f32,
    baseline: f32,
    clip: Clip,
    sel: Select.State,
    links: *const Link.Set,
) void {
    const y0 = @as(u32, row) * cell_h;
    const last: u16 = @intCast(@min(@as(usize, col1), line.len));
    const styles = screen.styles;
    const row_base = @as(u32, row) * screen.cols;
    // Spans are sorted; `li` walks them along the row.
    const spans = links.slice();
    var li: usize = 0;
    // The placeholder cell left of `c`, for diacritics a cell leaves out.
    var left: ?Placeholder = null;
    var c = col0;
    while (c < last) : (c += 1) {
        const cell = line[c];
        if (cell.codepoint < 0x20 or cell.codepoint == 0x7F) {
            left = null;
            continue;
        }
        const st = styles.of(cell);
        const x0 = @as(u32, c) * cell_w;
        if (st.image != 0 and cell.isCluster()) {
            const cps = styles.clusters.get(cell.codepoint - Term.cluster_base);
            if (cps[0] == Kitty.placeholder) {
                const ph = Placeholder.of(cps, st.image, if (c > col0) left else null);
                drawPlaceholder(self, screen, ph, x0, y0, cell_w, cell_h, clip);
                left = ph;
                continue;
            }
        }
        left = null;
        if (st.attrs.hidden) continue;
        const painted = paintColors(screen, st, sel.contains(c, row, @intCast(line.len)));
        const fg = packColor(painted.fg);
        const bg = packColor(painted.bg);
        if (cell.isCluster()) {
            drawCluster(self, styles.clusters.get(cell.codepoint - Term.cluster_base), st, x0, y0, cell_w, cell_h, type_ctx, size, baseline, fg, bg, clip);
        } else if (!(cell.codepoint >= 0x80 and Box.paint(
            self.pixels,
            self.width,
            self.height,
            @intCast(x0),
            @intCast(y0),
            cell_w,
            cell_h,
            fg,
            bg,
            .{ .x0 = clip.x0, .y0 = clip.y0, .x1 = clip.x1, .y1 = clip.y1 },
            cell.codepoint,
            st.attrs.bold,
        ))) {
            if (type_ctx) |ctx| {
                if (cell.codepoint != ' ') {
                    const face = Type.Style{ .bold = st.attrs.bold, .italic = st.attrs.italic };
                    var g = ctx.peekGlyphStyled(cell.codepoint, size, face);
                    if (g == null) {
                        g = ctx.ensureGlyphStyled(cell.codepoint, size, face) catch null;
                    }
                    if (g) |glyph| {
                        const ox: i32 = @intFromFloat(@round(@as(f32, @floatFromInt(x0)) + glyph.bearing_x));
                        const oy: i32 = @intFromFloat(@round(@as(f32, @floatFromInt(y0)) + baseline - glyph.bearing_y));
                        if (glyph.color) {
                            blitColorGlyph(self, glyph, ctx.color_atlas.pixels, ctx.color_atlas.width, ox, oy, clip);
                        } else {
                            // `drawCluster` calls it out of line.
                            blitGlyph(self, glyph, ctx.atlas.pixels, ctx.atlas.width, ox, oy, fg, bg, clip);
                        }
                    }
                }
            } else if (clip.y0 <= @as(i32, @intCast(y0)) and clip.y1 >= @as(i32, @intCast(y0 + cell_h))) {
                var y: u32 = 0;
                while (y < cell_h) : (y += 1) {
                    var x: u32 = 0;
                    while (x < cell_w) : (x += 1) {
                        const filled = cell.codepoint != ' ' and
                            x > 0 and y > 0 and
                            x + 1 < cell_w and y + 1 < cell_h;
                        if (filled) self.pixels[(y0 + y) * self.width + (x0 + x)] = fg;
                    }
                }
            }
        }
        const idx = row_base + c;
        while (li < spans.len and spans[li].hi < idx) li += 1;
        const in_link = li < spans.len and spans[li].lo <= idx;
        if ((st.attrs.underline or st.attrs.link or in_link) and clip.y0 <= @as(i32, @intCast(y0)) and clip.y1 >= @as(i32, @intCast(y0 + cell_h))) {
            const ul = if (st.attrs.ul_color)
                packColor(.{ .r = st.ul.r, .g = st.ul.g, .b = st.ul.b, .a = 255 })
            else
                fg;
            const style: u3 = if (st.attrs.underline_style != 0) st.attrs.underline_style else 1;
            drawUnderline(self, x0, y0, cell_w, cell_h, ul, style);
        }
    }
}

/// One kitty Unicode placeholder cell: which image cell it shows.
const Placeholder = struct {
    image: u32,
    row: u32,
    col: u32,

    /// `cps` is U+10EEEE and its diacritics (row, column, id high byte).
    /// Left out ones continue `left` (same image, same row, next column),
    /// as kitty does; without it they count from 0.
    fn of(cps: []const u32, low: u24, left: ?Placeholder) Placeholder {
        const row = if (cps.len > 1) Kitty.diacriticValue(cps[1]) else null;
        const col = if (cps.len > 2) Kitty.diacriticValue(cps[2]) else null;
        const msb = if (cps.len > 3) Kitty.diacriticValue(cps[3]) else null;
        var ph = Placeholder{ .image = low, .row = row orelse 0, .col = col orelse 0 };
        if (msb) |m| ph.image |= (m & 0xFF) << 24;
        if (left) |l| {
            const same = @as(u24, @truncate(l.image)) == low and (msb == null or l.image == ph.image) and
                (row == null or row.? == l.row);
            if (same and col == null) {
                ph.image = l.image;
                ph.row = l.row;
                ph.col = l.col + 1;
            }
        }
        return ph;
    }
};

/// Paints the part of `ph`'s virtual placement that falls on its cell: the
/// image scaled to fit the placement's cells, centered, as kitty does.
fn drawPlaceholder(self: *Frame, screen: *const Term.Screen, ph: Placeholder, x0: u32, y0: u32, cell_w: u32, cell_h: u32, clip: Clip) void {
    const store = &screen.kitty;
    const v = store.virtualFor(ph.image, 0) orelse return;
    const img = store.find(ph.image) orelse return;
    if (img.width == 0 or img.height == 0) return;
    if (img.rgba.len < @as(usize, img.width) * img.height * 4) return;
    const box = v.cells(img.*, cell_w, cell_h);
    if (ph.row >= box.rows or ph.col >= box.cols) return;
    const box_w = @as(u64, box.cols) * cell_w;
    const box_h = @as(u64, box.rows) * cell_h;
    var dest_w: u64 = box_w;
    var dest_h: u64 = box_h;
    if (@as(u128, img.width) * box_h > @as(u128, img.height) * box_w) {
        dest_h = @max(1, @as(u64, @intCast(@as(u128, img.height) * box_w / img.width)));
    } else {
        dest_w = @max(1, @as(u64, @intCast(@as(u128, img.width) * box_h / img.height)));
    }
    const dx: i64 = @as(i64, x0) - @as(i64, ph.col) * cell_w + @as(i64, @intCast((box_w - dest_w) / 2));
    const dy: i64 = @as(i64, y0) - @as(i64, ph.row) * cell_h + @as(i64, @intCast((box_h - dest_h) / 2));
    const cy0: u32 = @intCast(@max(@as(i64, clip.y0), @as(i64, y0)));
    const cy1: u32 = @intCast(@max(@as(i64, cy0), @min(@as(i64, clip.y1), @as(i64, y0) + cell_h)));
    blitRgba(self, img.rgba, img.width, img.height, 0, 0, img.width, img.height, dx, dy, dest_w, dest_h, x0, x0 + cell_w, cy0, cy1);
}

fn drawUnderline(self: *Frame, x0: u32, y0: u32, cell_w: u32, cell_h: u32, color: u32, style: u3) void {
    const y_base = y0 + cell_h -| 2;
    var x: u32 = 0;
    switch (style) {
        2 => { // double
            const y2 = y0 + cell_h -| 4;
            while (x < cell_w) : (x += 1) {
                self.pixels[y_base * self.width + (x0 + x)] = color;
                if (y2 >= y0) self.pixels[y2 * self.width + (x0 + x)] = color;
            }
        },
        3 => { // curly
            while (x < cell_w) : (x += 1) {
                const wave: u32 = if ((x / 2) % 2 == 0) 0 else 1;
                const uy = y_base -| wave;
                self.pixels[uy * self.width + (x0 + x)] = color;
            }
        },
        4 => { // dotted
            while (x < cell_w) : (x += 1) {
                if (x % 2 == 0) self.pixels[y_base * self.width + (x0 + x)] = color;
            }
        },
        5 => { // dashed
            while (x < cell_w) : (x += 1) {
                if (x % 6 < 4) self.pixels[y_base * self.width + (x0 + x)] = color;
            }
        },
        else => {
            while (x < cell_w) : (x += 1) {
                self.pixels[y_base * self.width + (x0 + x)] = color;
            }
        },
    }
}

/// Marks screen rows covered by visible placements (same geometry as blitKitty).
fn imageRows(screen: *const Term.Screen, cell_w: u32, cell_h: u32, rows: u16, out: *[max_rows]bool) void {
    const store = &screen.kitty;
    const base = screen.imageBase();
    for (store.placements.items) |p| {
        if (p.screen != @as(u1, if (screen.altScreen()) 1 else 0)) continue;
        const img = store.find(p.image_id) orelse continue;
        const size = p.pixelSize(img.*, cell_w, cell_h);
        if (size.width == 0 or size.height == 0) continue;
        const span: i64 = @intCast(@min(std.math.maxInt(u32), (size.height - 1) / cell_h + 1));
        const row = p.row - base;
        const r0: i64 = @max(0, row);
        const r1: i64 = @min(@as(i64, @min(rows, max_rows)), row + span);
        var r = r0;
        while (r < r1) : (r += 1) out[@intCast(r)] = true;
    }
    // Placeholder cells: scanned only while virtual placements exist.
    if (store.virtuals.items.len == 0) return;
    var r: u16 = 0;
    while (r < @min(rows, max_rows)) : (r += 1) {
        for (screen.rowCells(r)) |cell| {
            if (cell.isCluster() and screen.styles.of(cell).image != 0) {
                out[r] = true;
                break;
            }
        }
    }
}

fn shiftRows(comptime T: type, flags: *[max_rows]T, k: u16, dir: Shift) void {
    const zero = std.mem.zeroes(T);
    if (k >= max_rows) {
        flags.* = @splat(zero);
        return;
    }
    switch (dir) {
        .up => {
            std.mem.copyForwards(T, flags[0 .. max_rows - k], flags[k..]);
            @memset(flags[max_rows - k ..], zero);
        },
        .down => {
            std.mem.copyBackwards(T, flags[k..], flags[0 .. max_rows - k]);
            @memset(flags[0..k], zero);
        },
    }
}

/// Hash of every placement on `which` with the pixels and geometry it would
/// draw (absolute rows, so scrolling alone does not change it). 0 means no
/// placements.
fn imageSignature(screen: *const Term.Screen, which: u1, cell_w: u32, cell_h: u32) u64 {
    const store = &screen.kitty;
    var h = std.hash.Wyhash.init(0);
    var any = false;
    for (store.placements.items) |p| {
        if (p.screen != which) continue;
        any = true;
        std.hash.autoHash(&h, p.image_id);
        std.hash.autoHash(&h, p.row);
        std.hash.autoHash(&h, p.col);
        std.hash.autoHash(&h, [4]u32{ p.src_x, p.src_y, p.src_w, p.src_h });
        const img = store.find(p.image_id) orelse continue;
        const size = p.pixelSize(img.*, cell_w, cell_h);
        std.hash.autoHash(&h, img.serial);
        std.hash.autoHash(&h, img.rgba.len);
        std.hash.autoHash(&h, [2]u64{ size.width, size.height });
    }
    for (store.virtuals.items) |v| {
        any = true;
        std.hash.autoHash(&h, [4]u32{ v.image_id, v.place_id, v.columns, v.rows });
        const img = store.find(v.image_id) orelse continue;
        std.hash.autoHash(&h, img.serial);
        std.hash.autoHash(&h, img.rgba.len);
    }
    if (!any) return 0;
    return h.final() | 1;
}

/// Draws visible placements over framebuffer rows `clip_y0..clip_y1`.
fn blitKitty(self: *Frame, screen: *const Term.Screen, cell_w: u32, cell_h: u32, clip_y0: u32, clip_y1: u32) void {
    const store = &screen.kitty;
    if (store.placements.items.len == 0) return;
    const base = screen.imageBase();
    for (store.placements.items) |p| {
        if (p.screen != @as(u1, if (screen.altScreen()) 1 else 0)) continue;
        const img = store.find(p.image_id) orelse continue;
        if (img.rgba.len < @as(usize, img.width) * img.height * 4) continue;
        const size = p.pixelSize(img.*, cell_w, cell_h);
        const dest_w = size.width;
        const dest_h = size.height;
        const dx: i64 = @as(i64, p.col) * cell_w;
        const dy: i64 = (p.row - base) * cell_h;
        const src_x = @min(p.src_x, img.width);
        const src_y = @min(p.src_y, img.height);
        const crop_w: u32 = if (p.src_w == 0) img.width - src_x else @min(p.src_w, img.width - src_x);
        const crop_h: u32 = if (p.src_h == 0) img.height - src_y else @min(p.src_h, img.height - src_y);
        blitRgba(self, img.rgba, img.width, img.height, src_x, src_y, crop_w, crop_h, dx, dy, dest_w, dest_h, 0, self.width, clip_y0, clip_y1);
    }
}

/// Incremental floor(n * num / den) for n, n+1, ...
const Step = struct {
    q: u64,
    rem: u64,
    q_step: u64,
    r_step: u64,
    den: u64,

    fn init(n: u64, num: u64, den: u64) Step {
        const total = @as(u128, n) * num;
        return .{
            .q = @intCast(total / den),
            .rem = @intCast(total % den),
            .q_step = num / den,
            .r_step = num % den,
            .den = den,
        };
    }

    inline fn next(self: *Step) void {
        self.q += self.q_step;
        if (self.rem >= self.den - self.r_step) {
            self.rem -= self.den - self.r_step;
            self.q += 1;
        } else {
            self.rem += self.r_step;
        }
    }
};

fn blitRgba(
    self: *Frame,
    rgba: []const u8,
    stride_w: u32,
    stride_h: u32,
    src_x: u32,
    src_y: u32,
    src_w: u32,
    src_h: u32,
    dest_x: i64,
    dest_y: i64,
    dest_w: u64,
    dest_h: u64,
    clip_x0: u32,
    clip_x1: u32,
    clip_y0: u32,
    clip_y1: u32,
) void {
    _ = stride_h;
    if (src_w == 0 or src_h == 0 or dest_w == 0 or dest_h == 0) return;
    // Iterate only the intersection with the framebuffer rows being
    // repainted; placements may be much larger than the window or start
    // outside it.
    const x0: i64 = @max(clip_x0, dest_x);
    const y0: i64 = @max(clip_y0, dest_y);
    const x1: i64 = @intCast(@min(@as(i128, @min(self.width, clip_x1)), @as(i128, dest_x) + dest_w));
    const y1: i64 = @intCast(@min(@as(i128, @min(self.height, clip_y1)), @as(i128, dest_y) + dest_h));
    if (x0 >= x1 or y0 >= y1) return;
    // Exact floor(n * src / dest) stepped incrementally (Bresenham): one u128
    // division per axis per call, then only u64 adds per pixel.
    const xs = Step.init(@intCast(@as(i128, x0) - dest_x), src_w, dest_w);
    var ys = Step.init(@intCast(@as(i128, y0) - dest_y), src_h, dest_h);
    var py = y0;
    while (py < y1) : (py += 1) {
        const sy: u32 = src_y + @as(u32, @intCast(ys.q));
        ys.next();
        var xc = xs;
        var px = x0;
        while (px < x1) : (px += 1) {
            const sx: u32 = src_x + @as(u32, @intCast(xc.q));
            xc.next();
            const si = (@as(usize, sy) * stride_w + sx) * 4;
            const a = rgba[si + 3];
            if (a == 0) continue;
            const di = @as(usize, @intCast(py)) * self.width + @as(usize, @intCast(px));
            if (a == 255) {
                self.pixels[di] = (@as(u32, 255) << 24) |
                    (@as(u32, rgba[si]) << 16) |
                    (@as(u32, rgba[si + 1]) << 8) |
                    rgba[si + 2];
            } else {
                self.pixels[di] = mix(
                    self.pixels[di],
                    (@as(u32, 255) << 24) |
                        (@as(u32, rgba[si]) << 16) |
                        (@as(u32, rgba[si + 1]) << 8) |
                        rgba[si + 2],
                    a,
                );
            }
        }
    }
}

fn paintDebugOverlay(self: *Frame, screen: *const Term.Screen, cell_w: u32, cell_h: u32, cur: Term.Cursor) void {
    if (!Debug.live) return;
    const ov = screen.debug_overlay;
    if (!ov.any()) return;
    const g = screen.gridConst();
    const w = self.width;
    const h = self.height;
    const pix = self.pixels;
    const cols = screen.cols;
    const rows = screen.rows;
    const cw: i32 = @intCast(cell_w);
    const ch: i32 = @intCast(cell_h);

    var dirty_n: u16 = 0;
    var r: u16 = 0;
    while (r < rows) : (r += 1) {
        const y0: i32 = @as(i32, r) * ch;
        const y1 = y0 + ch;
        if (screen.lineDirty(r)) dirty_n += 1;
        if (ov.dirty and screen.lineDirty(r)) {
            const bar = @max(1, @min(2, cw));
            Debug.fill(pix, w, h, 0, y0, bar, ch, Debug.col_dirty);
        }
        if (ov.wrap and g.viewRowWrapped(r)) {
            const bar = @max(1, @min(2, cw));
            Debug.fill(pix, w, h, @as(i32, cols) * cw - bar, y0, bar, ch, Debug.col_wrap);
        }
        if (ov.grid) {
            Debug.hline(pix, w, h, 0, @intCast(w), y1 - 1, Debug.col_grid);
        }
        if (ov.wide) {
            const line = screen.rowCells(r);
            var c: u16 = 0;
            while (c < cols) : (c += 1) {
                const trail = line[c].codepoint == 0;
                const lead = c + 1 < cols and line[c].codepoint != 0 and line[c].codepoint != ' ' and line[c + 1].codepoint == 0;
                if (!trail and !lead) continue;
                const x0: i32 = @as(i32, c) * cw;
                Debug.hline(pix, w, h, x0, x0 + cw, y0, Debug.col_wide);
                if (ch > 1) Debug.hline(pix, w, h, x0, x0 + cw, y0 + 1, Debug.col_wide);
            }
        }
    }
    if (ov.grid) {
        var c: u16 = 1;
        while (c < cols) : (c += 1) {
            Debug.vline(pix, w, h, @as(i32, c) * cw, 0, @intCast(h), Debug.col_grid);
        }
    }
    if (ov.region) {
        const top: i32 = @as(i32, g.scroll_top) * ch;
        const bot: i32 = (@as(i32, g.scroll_bottom) + 1) * ch;
        Debug.hline(pix, w, h, 0, @intCast(w), top, Debug.col_region);
        Debug.hline(pix, w, h, 0, @intCast(w), bot - 1, Debug.col_region);
    }
    if (ov.cursor) {
        Debug.rect(pix, w, h, @as(i32, cur.col) * cw, @as(i32, cur.row) * ch, cw, ch, Debug.col_cursor);
    }
    if (ov.lcf and g.wrap_pending) {
        Debug.rect(pix, w, h, @as(i32, cur.col) * cw, @as(i32, cur.row) * ch, cw, ch, Debug.col_lcf);
    }
    if (ov.hud and h >= 8 and w >= 24) {
        var buf: [120]u8 = undefined;
        const text = std.fmt.bufPrint(&buf, "{d},{d}{s}{s}{s}{s}{s} {s} s{d} {d}-{d} D{d} o{d}{s}{s}", .{
            cur.row,
            cur.col,
            if (g.wrap_pending) " LCF" else "",
            if (screen.flags.auto_wrap) " W" else "",
            if (screen.flags.insert_mode) " I" else "",
            if (screen.which == 1) " ALT" else "",
            if (screen.flags.reverse) " REV" else "",
            @tagName(screen.mouse),
            screen.scrollOffset(),
            g.scroll_top,
            g.scroll_bottom,
            dirty_n,
            screen.debug_osc_id,
            if (screen.flags.sync_output) " SYNC" else "",
            if (screen.notify_pending) " NTF" else "",
        }) catch buf[0..0];
        const tw = Debug.textWidth(text);
        const pad: i32 = 2;
        Debug.fill(pix, w, h, 1, 1, tw + pad * 2, 5 + pad * 2, Debug.col_hud_bg);
        Debug.text(pix, w, h, 1 + pad, 1 + pad, text, Debug.col_hud_fg);
    }
}

fn nowNs() i128 {
    return @intCast(std.Io.Timestamp.now(std.Io.Threaded.global_single_threaded.io(), .awake).nanoseconds);
}

fn paintCursor(self: *Frame, col: u16, row: u16, cell_w: u32, cell_h: u32, style: Term.CursorStyle) void {
    const x0 = @as(u32, col) * cell_w;
    const y0 = @as(u32, row) * cell_h;
    switch (style) {
        .block => invertRect(self, x0, y0, cell_w, cell_h),
        .underline => {
            const h = @max(1, @min(2, cell_h));
            invertRect(self, x0, y0 + cell_h - h, cell_w, h);
        },
        .bar => {
            const w = @max(1, @min(2, cell_w));
            invertRect(self, x0, y0, w, cell_h);
        },
    }
}

fn invertRect(self: *Frame, x0: u32, y0: u32, w: u32, h: u32) void {
    var y: u32 = 0;
    while (y < h) : (y += 1) {
        var x: u32 = 0;
        while (x < w) : (x += 1) {
            const i = (y0 + y) * self.width + (x0 + x);
            const p = self.pixels[i];
            const a = p >> 24;
            const r = 255 - ((p >> 16) & 0xff);
            const g = 255 - ((p >> 8) & 0xff);
            const b = 255 - (p & 0xff);
            self.pixels[i] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
}

fn fillRect(self: *Frame, x0: u32, y0: u32, w: u32, h: u32, color: u32) void {
    if (w == self.width and x0 == 0) {
        const start = y0 * self.width;
        @memset(self.pixels[start .. start + h * self.width], color);
        return;
    }
    var y: u32 = 0;
    while (y < h) : (y += 1) {
        const row = self.pixels[(y0 + y) * self.width + x0 ..][0..w];
        @memset(row, color);
    }
}

fn blitColorGlyph(
    self: *Frame,
    g: Type.Glyph,
    atlas: []const u32,
    atlas_w: u32,
    origin_x: i32,
    origin_y: i32,
    clip: Clip,
) void {
    if (g.width == 0 or g.height == 0) return;
    var x0 = origin_x;
    var y0 = origin_y;
    var x1 = origin_x + @as(i32, g.width);
    var y1 = origin_y + @as(i32, g.height);
    var src_x: i32 = 0;
    var src_y: i32 = 0;
    if (x0 < clip.x0) {
        src_x += clip.x0 - x0;
        x0 = clip.x0;
    }
    if (y0 < clip.y0) {
        src_y += clip.y0 - y0;
        y0 = clip.y0;
    }
    if (x1 > clip.x1) x1 = clip.x1;
    if (y1 > clip.y1) y1 = clip.y1;
    if (x0 >= x1 or y0 >= y1) return;
    const dst_w: u32 = @intCast(x1 - x0);
    const dst_h: u32 = @intCast(y1 - y0);
    const ax = @as(u32, g.atlas_x) + @as(u32, @intCast(src_x));
    const ay = @as(u32, g.atlas_y) + @as(u32, @intCast(src_y));
    const dst_y: u32 = @intCast(y0);
    const dst_x: u32 = @intCast(x0);
    var row: u32 = 0;
    while (row < dst_h) : (row += 1) {
        const atlas_row = atlas[@as(usize, ay + row) * atlas_w + ax ..][0..dst_w];
        const pix_row = self.pixels[@as(usize, dst_y + row) * self.width + dst_x ..][0..dst_w];
        var col: u32 = 0;
        while (col < dst_w) : (col += 1) {
            const px = atlas_row[col];
            const a: u8 = @intCast(px >> 24);
            if (a == 0) continue;
            if (a == 255) {
                pix_row[col] = px | 0xff000000;
            } else {
                pix_row[col] = mix(pix_row[col], px | 0xff000000, a);
            }
        }
    }
}

fn blitGlyph(
    self: *Frame,
    g: Type.Glyph,
    atlas: []const u8,
    atlas_w: u32,
    origin_x: i32,
    origin_y: i32,
    fg: u32,
    bg: u32,
    clip: Clip,
) void {
    if (g.width == 0 or g.height == 0) return;
    var x0 = origin_x;
    var y0 = origin_y;
    var x1 = origin_x + @as(i32, g.width);
    var y1 = origin_y + @as(i32, g.height);
    var src_x: i32 = 0;
    var src_y: i32 = 0;
    if (x0 < clip.x0) {
        src_x += clip.x0 - x0;
        x0 = clip.x0;
    }
    if (y0 < clip.y0) {
        src_y += clip.y0 - y0;
        y0 = clip.y0;
    }
    if (x1 > clip.x1) x1 = clip.x1;
    if (y1 > clip.y1) y1 = clip.y1;
    if (x0 >= x1 or y0 >= y1) return;
    const dst_w: u32 = @intCast(x1 - x0);
    const dst_h: u32 = @intCast(y1 - y0);
    const ax = @as(u32, g.atlas_x) + @as(u32, @intCast(src_x));
    const ay = @as(u32, g.atlas_y) + @as(u32, @intCast(src_y));
    const dst_y: u32 = @intCast(y0);
    const dst_x: u32 = @intCast(x0);
    var row: u32 = 0;
    if (dst_w == vec_len) {
        const Cover = @Vector(vec_len, u8);
        const Pix = @Vector(vec_len, u32);
        const fg_v: Pix = @splat(fg);
        const bg_v: Pix = @splat(bg);
        const zero_c: Cover = @splat(0);
        const full_c: Cover = @splat(255);
        while (row < dst_h) : (row += 1) {
            const atlas_row = atlas[@as(usize, ay + row) * atlas_w + ax ..][0..vec_len];
            const pix_row = self.pixels[@as(usize, dst_y + row) * self.width + dst_x ..][0..vec_len];
            const cover: Cover = atlas_row.*;
            const is_zero = cover == zero_c;
            if (@reduce(.And, is_zero)) continue;
            const is_full = cover == full_c;
            if (@reduce(.And, is_full)) {
                pix_row.* = @as([vec_len]u32, fg_v);
                continue;
            }
            const dest: Pix = pix_row.*;
            var out = mixVec(bg_v, fg_v, cover);
            out = @select(u32, is_full, fg_v, out);
            out = @select(u32, is_zero, dest, out);
            pix_row.* = @as([vec_len]u32, out);
        }
        return;
    }
    while (row < dst_h) : (row += 1) {
        const atlas_row = atlas[@as(usize, ay + row) * atlas_w + ax ..][0..dst_w];
        const pix_row = self.pixels[@as(usize, dst_y + row) * self.width + dst_x ..][0..dst_w];
        var col: u32 = 0;
        if (dst_w >= vec_len) {
            const Cover = @Vector(vec_len, u8);
            const Pix = @Vector(vec_len, u32);
            const fg_v: Pix = @splat(fg);
            const bg_v: Pix = @splat(bg);
            const zero_c: Cover = @splat(0);
            const full_c: Cover = @splat(255);
            while (col + vec_len <= dst_w) : (col += vec_len) {
                const cover: Cover = atlas_row[col..][0..vec_len].*;
                const is_zero = cover == zero_c;
                if (@reduce(.And, is_zero)) continue;
                const is_full = cover == full_c;
                if (@reduce(.And, is_full)) {
                    pix_row[col..][0..vec_len].* = @as([vec_len]u32, fg_v);
                    continue;
                }
                const dest: Pix = pix_row[col..][0..vec_len].*;
                var out = mixVec(bg_v, fg_v, cover);
                out = @select(u32, is_full, fg_v, out);
                out = @select(u32, is_zero, dest, out);
                pix_row[col..][0..vec_len].* = @as([vec_len]u32, out);
            }
        }
        while (col < dst_w) : (col += 1) {
            const cover = atlas_row[col];
            if (cover == 0) continue;
            if (cover == 255) {
                pix_row[col] = fg;
            } else {
                pix_row[col] = mix(bg, fg, cover);
            }
        }
    }
}

inline fn lerpChan(t: u32, fg: u32, bg: u32) u32 {
    return (t * fg + (255 - t) * bg) * 257 >> 16;
}

fn mix(bg: u32, fg: u32, cover: u8) u32 {
    const t: u32 = cover;
    const br = (bg >> 16) & 0xff;
    const bg_ = (bg >> 8) & 0xff;
    const bb = bg & 0xff;
    const ba = (bg >> 24) & 0xff;
    const fr = (fg >> 16) & 0xff;
    const fg_ = (fg >> 8) & 0xff;
    const fb = fg & 0xff;
    return (ba << 24) | (lerpChan(t, fr, br) << 16) | (lerpChan(t, fg_, bg_) << 8) | lerpChan(t, fb, bb);
}

fn mixVec(bg: @Vector(vec_len, u32), fg: @Vector(vec_len, u32), cover: @Vector(vec_len, u8)) @Vector(vec_len, u32) {
    const t: @Vector(vec_len, u32) = @intCast(cover);
    const u = @as(@Vector(vec_len, u32), @splat(255)) - t;
    const ff: @Vector(vec_len, u32) = @splat(0xff);
    const s8: @Vector(vec_len, u5) = @splat(8);
    const s16: @Vector(vec_len, u5) = @splat(16);
    const s24: @Vector(vec_len, u5) = @splat(24);
    const k: @Vector(vec_len, u32) = @splat(257);
    const sh: @Vector(vec_len, u5) = @splat(16);
    const br = (bg >> s16) & ff;
    const bg_ = (bg >> s8) & ff;
    const bb = bg & ff;
    const ba = (bg >> s24) & ff;
    const fr = (fg >> s16) & ff;
    const fg_ = (fg >> s8) & ff;
    const fb = fg & ff;
    const r = (t * fr + u * br) * k >> sh;
    const g = (t * fg_ + u * bg_) * k >> sh;
    const b = (t * fb + u * bb) * k >> sh;
    return (ba << s24) | (r << s16) | (g << s8) | b;
}

test "image anchors follow wrapped text through repeated width changes" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 8, 4, 20, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.cell_px_w = 4;
    vt.cell_px_h = 4;
    vt.feedText("abcdefghijklmnop");
    _ = vt.kitty.feed("\x1b_Ga=T,f=32,s=1,v=1,i=8,C=1,c=1,r=1;/wAA/w==\x1b\\", .{ .row = 0, .col = 5, .cell_w = 4, .cell_h = 4 }, 8, 4, 0);
    var frame = try Frame.init(a, 32, 16);
    defer frame.deinit();
    for (0..3) |_| {
        for ([_]struct { cols: u16, rows: u16, row: i64, col: i32 }{
            .{ .cols = 4, .rows = 6, .row = 1, .col = 1 },
            .{ .cols = 8, .rows = 4, .row = 0, .col = 5 },
        }) |size| {
            try vt.resize(size.cols, size.rows);
            try frame.resize(@as(u32, size.cols) * 4, @as(u32, size.rows) * 4);
            vt.prepareImages();
            frame.render(&vt, 4, 4, null, 8);
            try std.testing.expectEqual(@as(usize, 1), vt.kitty.placements.items.len);
            const p = vt.kitty.placements.items[0];
            try std.testing.expectEqual(size.row, p.row - vt.imageBase());
            try std.testing.expectEqual(size.col, p.col);
            const pixel: usize = @intCast(size.row * 4 * frame.width + size.col * 4);
            try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[pixel]);
            vt.clearDirty();
        }
    }
}

test "history images survive reflow instead of being deleted" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 4, 4, 20, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.cell_px_w = 4;
    vt.cell_px_h = 4;
    vt.feedText("abcdefgh");
    _ = vt.kitty.feed("\x1b_Ga=T,f=32,s=1,v=1,i=8,C=1,c=1,r=1;/wAA/w==\x1b\\", .{ .row = 1, .col = 1, .cell_w = 4, .cell_h = 4 }, 4, 4, 0);
    vt.regionScrollUp(2);
    vt.viewScroll(2);
    try vt.resize(8, 4);
    var frame = try Frame.init(a, 32, 16);
    defer frame.deinit();
    vt.prepareImages();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expect(vt.kitty.find(8) != null);
    try std.testing.expectEqual(@as(usize, 1), vt.kitty.placements.items.len);
    try std.testing.expectEqual(@as(i64, 0), vt.kitty.placements.items[0].row - vt.imageBase());
    try std.testing.expectEqual(@as(i32, 5), vt.kitty.placements.items[0].col);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[20]);
}

test "reflow preserves the scrolled viewport over an image" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 4, 4, 50, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.cell_px_w = 4;
    vt.cell_px_h = 4;
    _ = vt.kitty.feed("\x1b_Ga=T,f=32,s=1,v=1,i=8,C=1,c=1,r=1;/wAA/w==\x1b\\", .{ .row = 1, .col = 1, .cell_w = 4, .cell_h = 4 }, 4, 4, 0);
    const text: [80]u8 = @splat('a');
    vt.feedText(&text);
    vt.viewScroll(1000);
    try vt.resize(8, 4);
    try std.testing.expect(vt.scrollOffset() > 0);
    var frame = try Frame.init(a, 32, 16);
    defer frame.deinit();
    vt.prepareImages();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[20]);
}

test "blank-cell images survive lazy decode redraw and font-sized resize" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 8, 4, 20, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.cell_px_w = 4;
    vt.cell_px_h = 4;
    _ = vt.kitty.feed("\x1b_Ga=T,f=32,s=1,v=1,i=8,C=1,c=1,r=1;/wAA/w==\x1b\\", .{ .row = 2, .col = 5, .cell_w = 4, .cell_h = 4 }, 8, 4, 0);
    try std.testing.expect(vt.kitty.find(8).?.pending != null);
    try vt.resize(4, 4); // Resize before the first decode.
    var frame = try Frame.init(a, 16, 16);
    defer frame.deinit();
    vt.prepareImages();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[12 * 16 + 4]);
    try std.testing.expect(vt.kitty.find(8).?.pending == null);
    vt.clearDirty();
    frame.invalidate();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[12 * 16 + 4]);
    vt.cell_px_w = 8;
    vt.cell_px_h = 8;
    try frame.resize(32, 32);
    vt.prepareImages();
    frame.render(&vt, 8, 8, null, 16);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[24 * 32 + 8]);
    try vt.resize(8, 4);
    try frame.resize(64, 32);
    vt.prepareImages();
    frame.render(&vt, 8, 8, null, 16);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[16 * 64 + 40]);
}

test "cached image can be placed again after screen clear and placement deletion" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 4, 4, 20, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.cell_px_w = 4;
    vt.cell_px_h = 4;
    _ = vt.kitty.feed("\x1b_Ga=T,f=32,s=1,v=1,i=8,C=1,c=1,r=1,q=2;/wAA/w==\x1b\\", .{ .cell_w = 4, .cell_h = 4 }, 4, 4, 0);
    var frame = try Frame.init(a, 16, 16);
    defer frame.deinit();
    vt.prepareImages();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[0]);
    vt.ed(2);
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xff000000), frame.pixels[0]);
    try std.testing.expectEqual(@as(usize, 0), vt.kitty.placements.items.len);
    try std.testing.expect(vt.kitty.find(8) != null);
    for (0..2) |_| {
        _ = vt.kitty.feed("\x1b_Ga=p,i=8,C=1,c=1,r=1,q=2;\x1b\\", .{ .cell_w = 4, .cell_h = 4 }, 4, 4, 0);
        vt.markDirtyAll();
        vt.prepareImages();
        frame.render(&vt, 4, 4, null, 8);
        try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[0]);
        _ = vt.kitty.feed("\x1b_Ga=d,d=i,i=8,q=2;\x1b\\", .{}, 4, 4, 0);
        frame.render(&vt, 4, 4, null, 8);
        try std.testing.expectEqual(@as(u32, 0xff000000), frame.pixels[0]);
    }
}

test "image anchors account for wide glyph wrap padding" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 4, 4, 20, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.cell_px_w = 4;
    vt.cell_px_h = 4;
    vt.feedText("ab\u{4e2d}X");
    _ = vt.kitty.feed("\x1b_Ga=T,f=32,s=1,v=1,i=8,C=1,c=1,r=1;/wAA/w==\x1b\\", .{ .row = 0, .col = 2, .cell_w = 4, .cell_h = 4 }, 4, 4, 0);
    try vt.resize(3, 6);
    var frame = try Frame.init(a, 12, 24);
    defer frame.deinit();
    vt.prepareImages();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(i64, 1), vt.kitty.placements.items[0].row - vt.imageBase());
    try std.testing.expectEqual(@as(i32, 0), vt.kitty.placements.items[0].col);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[4 * 12]);
}

test "debug overlay paints grid" {
    if (!Debug.live) return;
    const gpa = std.testing.allocator;
    var dummy: [1]u8 = .{0};
    var vt = try Term.VtState.init(gpa, 4, 2, 2, &dummy);
    defer vt.deinit();
    vt.debug_overlay = .{ .grid = true };
    var frame = try Frame.init(gpa, 4 * 8, 2 * 8);
    defer frame.deinit();
    frame.render(&vt, 8, 8, null, 8);
    var found = false;
    for (frame.pixels) |px| {
        if (px == Debug.col_grid) {
            found = true;
            break;
        }
    }
    try std.testing.expect(found);
}

test "graphics repaint after deletion and clip oversized placement" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 2, 2, 8, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    var frame = try Frame.init(a, 8, 8);
    defer frame.deinit();
    _ = vt.kitty.feed("\x1b_Ga=T,f=32,s=1,v=1,i=4,C=1,c=1073741824,r=1;/wAA/w==\x1b\\", .{}, 2, 2, 0);
    vt.prepareImages();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[0]);
    vt.clearDirty();
    _ = vt.kitty.feed("\x1b_Ga=d,d=a,q=2\x1b\\", .{}, 2, 2, 0);
    vt.markDirtyAll();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xff000000), frame.pixels[0]);
}

test "kitty image scrolls with output and returns in scrollback" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 4, 4, 8, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.cell_px_w = 4;
    vt.cell_px_h = 4;
    var frame = try Frame.init(a, 16, 16);
    defer frame.deinit();

    _ = vt.kitty.feed("\x1b_Ga=T,f=32,s=1,v=1,i=4,C=1,c=1,r=1;/wAA/w==\x1b\\", .{ .row = 1, .col = 0 }, 4, 4, 0);
    vt.prepareImages();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[4 * 16]);
    vt.clearDirty();

    vt.regionScrollUp(1);
    vt.prepareImages();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[0]);
    try std.testing.expectEqual(@as(u32, 0xff000000), frame.pixels[4 * 16]);
    vt.clearDirty();

    vt.regionScrollUp(1);
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xff000000), frame.pixels[0]);
    vt.clearDirty();

    vt.grid().scroll = 2;
    vt.markDirtyAll();
    vt.prepareImages();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[4 * 16]);
    try std.testing.expectEqual(@as(u32, 0xff000000), frame.pixels[0]);
}

test "incremental render after multi-line scroll and image moves matches full render" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 6, 6, 32, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    var frame = try Frame.init(a, 24, 24);
    defer frame.deinit();
    var fresh = try Frame.init(a, 24, 24);
    defer fresh.deinit();
    const line = struct {
        fn go(t: *Term.VtState, n: u8) void {
            var c: u8 = 0;
            while (c < 4) : (c += 1) t.printCodepoint('A' + (n + c) % 26);
            t.carriageReturn();
            t.index();
        }
    }.go;
    var n: u8 = 0;
    // Steps: scroll by k lines; image placed, scrolled with text, deleted.
    const steps = [_]struct { lines: u8, image: enum { none, place, delete } }{
        .{ .lines = 8, .image = .none },
        .{ .lines = 3, .image = .none },
        .{ .lines = 1, .image = .place },
        .{ .lines = 2, .image = .none },
        .{ .lines = 0, .image = .delete },
        .{ .lines = 4, .image = .none },
    };
    for (steps) |step| {
        for (0..step.lines) |_| {
            line(&vt, n);
            n +%= 1;
        }
        switch (step.image) {
            .none => {},
            .place => _ = vt.kitty.feed("\x1b_Ga=T,f=32,s=1,v=1,i=4,C=1,c=2,r=2;/wAA/w==\x1b\\", .{ .row = 2, .col = 1 }, 6, 6, 0),
            .delete => _ = vt.kitty.feed("\x1b_Ga=d,d=a,q=2\x1b\\", .{}, 6, 6, 0),
        }
        // Shifts that leave most rows matching must be detected.
        if (step.lines > 0 and step.lines <= 3 and frame.prev.len != 0) {
            try std.testing.expectEqual(@as(i32, step.lines), scrollDelta(&vt, frame.prev, 6, 6));
        }
        vt.prepareImages();
        frame.render(&vt, 4, 4, null, 8);
        vt.clearDirty();
        fresh.invalidate();
        fresh.forgetPrev();
        fresh.render(&vt, 4, 4, null, 8);
        try std.testing.expectEqualSlices(u32, fresh.pixels, frame.pixels);
    }
}

test "static images are not re-blitted yet match full renders through edits scrolls and id reuse" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 6, 6, 32, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    var frame = try Frame.init(a, 24, 24);
    defer frame.deinit();
    var fresh = try Frame.init(a, 24, 24);
    defer fresh.deinit();
    // 2x2 RGBA with opaque, half-alpha and transparent pixels, over text.
    const img_a = "\x1b_Ga=T,f=32,s=2,v=2,i=4,C=1,c=3,r=3,q=2;/wAA/wD/AIAAAAAAAAD//w==\x1b\\";
    const img_b = "\x1b_Ga=T,f=32,s=2,v=2,i=4,C=1,c=3,r=3,q=2;CQkJ/8hkAEAAAAAAMjxG/w==\x1b\\";
    const put = struct {
        fn go(t: *Term.VtState, row: u16, col: u16, cp: u21) void {
            const g = t.grid();
            g.cursor.row = row;
            g.cursor.col = col;
            g.wrap_pending = false;
            t.printCodepoint(cp);
        }
    }.go;
    const Action = union(enum) { place: struct { seq: []const u8, row: u16 }, edit: struct { row: u16, col: u16, cp: u21 }, lines: u8, blank_lines: u8, idle };
    const steps = [_]Action{
        .{ .edit = .{ .row = 2, .col = 2, .cp = 'x' } },
        .{ .place = .{ .seq = img_a, .row = 1 } },
        .idle,
        .{ .edit = .{ .row = 2, .col = 2, .cp = 'y' } },
        .{ .edit = .{ .row = 3, .col = 3, .cp = 'z' } },
        .{ .edit = .{ .row = 0, .col = 0, .cp = 'q' } },
        .{ .place = .{ .seq = img_b, .row = 1 } },
        .{ .lines = 1 },
        .{ .blank_lines = 1 },
        .{ .lines = 2 },
        .{ .edit = .{ .row = 1, .col = 2, .cp = 'w' } },
        // Touching the bottom edge: scrolls expose rows that held image pixels.
        .{ .place = .{ .seq = img_a, .row = 3 } },
        .{ .blank_lines = 1 },
        .{ .lines = 1 },
        .{ .blank_lines = 2 },
    };
    frame.render(&vt, 4, 4, null, 8);
    vt.clearDirty();
    var n: u8 = 0;
    for (steps, 0..) |step, i| {
        errdefer std.debug.print("step {d}: {any}\n", .{ i, step });
        var expect_rows: ?u32 = null;
        switch (step) {
            .place => |pl| {
                const g = vt.grid();
                g.cursor.row = pl.row;
                g.cursor.col = 1;
                _ = vt.kitty.feed(pl.seq, .{ .row = pl.row, .col = 1, .base = @intCast(vt.imageBase()), .cell_w = 4, .cell_h = 4 }, 6, 6, 0);
            },
            .edit => |e| {
                put(&vt, e.row, e.col, e.cp);
                expect_rows = 1;
            },
            .lines, .blank_lines => |k| for (0..k) |_| {
                const g = vt.grid();
                g.cursor.row = 5;
                g.cursor.col = 0;
                if (step == .lines) {
                    for (0..4) |c| vt.printCodepoint('A' + @as(u21, (n +% @as(u8, @intCast(c))) % 26));
                    n +%= 1;
                }
                vt.carriageReturn();
                vt.index();
            },
            .idle => expect_rows = 0,
        }
        vt.prepareImages();
        frame.render(&vt, 4, 4, null, 8);
        vt.clearDirty();
        // An edit under a static image repaints only its own row.
        if (expect_rows) |rows| try std.testing.expectEqual(rows * 4, frame.dirty_h);
        fresh.invalidate();
        fresh.forgetPrev();
        fresh.render(&vt, 4, 4, null, 8);
        try std.testing.expectEqualSlices(u32, fresh.pixels, frame.pixels);
    }
}

test "scrolling the cursor out from under an image leaves no inverted pixels" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 6, 6, 32, &storage);
    defer vt.deinit();
    var frame = try Frame.init(a, 24, 24);
    defer frame.deinit();
    var fresh = try Frame.init(a, 24, 24);
    defer fresh.deinit();
    for (0..6) |r| {
        const g = vt.grid();
        g.cursor.row = @intCast(r);
        g.cursor.col = 0;
        for (0..5) |c| vt.printCodepoint('a' + @as(u21, @intCast((r * 5 + c) % 26)));
    }
    // Opaque image over row 2; the cursor sits beneath it.
    _ = vt.kitty.feed("\x1b_Ga=T,f=32,s=1,v=1,i=4,C=1,c=3,r=1,q=2;/wAA/w==\x1b\\", .{ .row = 2, .col = 0, .cell_w = 4, .cell_h = 4 }, 6, 6, 0);
    vt.grid().cursor = .{ .row = 2, .col = 1 };
    vt.grid().wrap_pending = false;
    for (0..3) |step| {
        if (step != 0) vt.regionScrollUp(1);
        vt.prepareImages();
        frame.render(&vt, 4, 4, null, 8);
        vt.clearDirty();
        fresh.invalidate();
        fresh.forgetPrev();
        fresh.render(&vt, 4, 4, null, 8);
        try std.testing.expectEqualSlices(u32, fresh.pixels, frame.pixels);
    }
}

test "incremental render matches full render across style compactions and recolors" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 6, 4, 8, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.styles.limit = 8;
    var frame = try Frame.init(a, 24, 16);
    defer frame.deinit();
    var fresh = try Frame.init(a, 24, 16);
    defer fresh.deinit();
    var prng = std.Random.DefaultPrng.init(7);
    const rnd = prng.random();
    var compactions: u32 = 0;
    for (0..300) |step| {
        // A few cells in new colors: dirty rows are checked against the
        // frame's snapshot by style id, which compactions renumber.
        for (0..3) |_| {
            const g = vt.grid();
            g.cursor = .{ .row = rnd.uintLessThan(u16, 4), .col = rnd.uintLessThan(u16, 6) };
            g.wrap_pending = false;
            g.fg = .{ .r = rnd.int(u8), .g = rnd.int(u8), .b = rnd.int(u8) };
            g.attrs.fg_explicit = rnd.boolean();
            g.bg = .{ .r = rnd.uintLessThan(u8, 4), .g = 0, .b = 0 };
            g.attrs.bg_explicit = rnd.boolean();
            const gen = vt.styles.gen;
            vt.printCodepoint('a' + rnd.uintLessThan(u8, 3));
            if (vt.styles.gen != gen) compactions += 1;
        }
        if (step % 25 == 24) vt.setDefaultColor(step % 50 == 24, .{ .r = 9, .g = 9, .b = @intCast(step % 256) });
        frame.render(&vt, 4, 4, null, 8);
        vt.clearDirty();
        fresh.invalidate();
        fresh.forgetPrev();
        fresh.render(&vt, 4, 4, null, 8);
        try std.testing.expectEqualSlices(u32, fresh.pixels, frame.pixels);
    }
    try std.testing.expect(compactions > 10);
}

test "a compaction that hands a dead style's id to a new one repaints" {
    const a = std.testing.allocator;
    var storage: [4096]u8 = undefined;
    var vt = try Term.VtState.init(a, 2, 1, 1, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    var frame = try Frame.init(a, 8, 4);
    defer frame.deinit();
    var fresh = try Frame.init(a, 8, 4);
    defer fresh.deinit();
    const g = vt.grid();
    g.bg = .{ .r = 200, .g = 0, .b = 0 };
    vt.printCodepoint('a');
    const first = vt.grid().cellAt(0, 0);
    frame.render(&vt, 4, 4, null, 8);
    vt.clearDirty();
    // Same character in another style; the old style dies and the
    // compaction gives its id to the new one: same cell bits as the
    // frame's snapshot, different colors.
    g.cursor.col = 0;
    g.wrap_pending = false;
    g.bg = .{ .r = 0, .g = 0, .b = 200 };
    vt.printCodepoint('a');
    vt.styles.compact();
    try std.testing.expectEqual(first, vt.grid().cellAt(0, 0));
    frame.render(&vt, 4, 4, null, 8);
    fresh.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqualSlices(u32, fresh.pixels, frame.pixels);
}

test "a combining mark draws over its base cell" {
    const a = std.testing.allocator;
    const io = std.testing.io;
    const file = std.Io.Dir.openFileAbsolute(io, "/usr/share/fonts/TTF/DejaVuSansMono.ttf", .{}) catch return error.SkipZigTest;
    defer file.close(io);
    const n = try file.length(io);
    const bytes = try a.alloc(u8, n);
    defer a.free(bytes);
    _ = try file.readPositionalAll(io, bytes, 0);
    var ctx = try Type.Context.init(a, .{ .atlas_width = 256, .atlas_height = 256, .cache_capacity = 64 });
    defer ctx.deinit();
    _ = try ctx.addFont(bytes, .{});
    var storage: [16]u8 = undefined;
    var vt = try Term.VtState.init(a, 4, 1, 1, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    var frame = try Frame.init(a, 4 * 10, 22);
    defer frame.deinit();
    // "e" and "e" + acute: the accent adds ink above the e, in its cell.
    vt.feedText("ee\u{301}");
    try std.testing.expect(vt.cell(0, 1).isCluster());
    frame.render(&vt, 10, 22, &ctx, 16);
    const bg = Frame.pack(vt.scheme.bg);
    var ink: [2]u32 = .{ 0, 0 };
    for (0..2) |c| {
        for (0..22) |y| for (0..10) |x| {
            if (frame.pixels[y * frame.width + c * 10 + x] != bg) ink[c] += 1;
        };
    }
    try std.testing.expect(ink[0] > 0);
    try std.testing.expect(ink[1] > ink[0]);
}

test "reverse mode repaints previously rendered cells" {
    const a = std.testing.allocator;
    var storage: [32]u8 = undefined;
    var vt = try Term.VtState.init(a, 4, 2, 4, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.feedText("hello");
    var frame = try Frame.init(a, 16, 8);
    defer frame.deinit();
    var fresh = try Frame.init(a, 16, 8);
    defer fresh.deinit();
    frame.render(&vt, 4, 4, null, 8);
    vt.clearDirty();
    for ([_]bool{ true, false }) |enabled| {
        vt.setPrivate(&.{5}, enabled);
        frame.render(&vt, 4, 4, null, 8);
        fresh.invalidate();
        fresh.render(&vt, 4, 4, null, 8);
        try std.testing.expectEqualSlices(u32, fresh.pixels, frame.pixels);
        vt.clearDirty();
    }
}

test "cursor follows padded wide glyph during reflow" {
    const a = std.testing.allocator;
    var storage: [32]u8 = undefined;
    var vt = try Term.VtState.init(a, 4, 4, 16, &storage);
    defer vt.deinit();
    vt.feedText("ab\u{754c}");
    try vt.resize(3, 4);
    vt.feedText("Z");
    try std.testing.expectEqual(@as(u21, 0), vt.grid().cellAt(1, 1).codepoint);
    try std.testing.expectEqual(@as(u21, 'Z'), vt.grid().cellAt(1, 2).codepoint);
}

test "scrolling does not leave selection painted at old content position" {
    const a = std.testing.allocator;
    var storage: [32]u8 = undefined;
    var vt = try Term.VtState.init(a, 4, 4, 16, &storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.feedText("AAAABBBBCCCCDDDD");
    var frame = try Frame.init(a, 16, 16);
    defer frame.deinit();
    var fresh = try Frame.init(a, 16, 16);
    defer fresh.deinit();
    var sel: Select.State = .{};
    sel.begin(1, 2);
    frame.renderSel(&vt, 4, 4, null, 8, sel);
    vt.clearDirty();
    vt.regionScrollUp(1);
    frame.renderSel(&vt, 4, 4, null, 8, sel);
    fresh.renderSel(&vt, 4, 4, null, 8, sel);
    try std.testing.expectEqualSlices(u32, fresh.pixels, frame.pixels);
}

test "reflow retains styled spaces" {
    const a = std.testing.allocator;
    var storage: [32]u8 = undefined;
    var vt = try Term.VtState.init(a, 4, 4, 16, &storage);
    defer vt.deinit();
    vt.grid().bg = .{ .r = 200, .g = 0, .b = 0 };
    vt.feedText(" ");
    vt.grid().bg = vt.scheme.bg;
    try vt.resize(5, 4);
    try std.testing.expectEqual(@as(u8, 200), vt.styleOf(vt.grid().cellAt(0, 0)).bg.r);
}

test "shrinking height keeps cursor content" {
    const a = std.testing.allocator;
    var storage: [32]u8 = undefined;
    var vt = try Term.VtState.init(a, 4, 4, 16, &storage);
    defer vt.deinit();
    vt.feedText("AAAABBBBCCCCDDDD");
    try vt.resize(4, 2);
    try std.testing.expectEqual(@as(u21, 'D'), vt.grid().cellAt(vt.cursor().row, 0).codepoint);
    try std.testing.expect(vt.grid().wrap_pending);
}

test "height shrink keeps graphics anchored to the retained text" {
    const a = std.testing.allocator;
    var vt = try Term.VtState.init(a, 4, 4, 16, &.{});
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.feedText("AAAABBBBCCCCDDDD");
    const pixels = try a.dupe(u8, &.{ 255, 0, 0, 255 });
    vt.kitty.placeBitmap(pixels, 1, 1, .{ .row = 3 }, 0, 1, 1);
    try vt.resize(4, 2);
    try std.testing.expectEqual(@as(i64, 3), vt.kitty.placements.items[0].row);
    try std.testing.expectEqual(@as(i64, 2), vt.imageBase());
    var frame = try Frame.init(a, 16, 8);
    defer frame.deinit();
    vt.prepareImages();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(@as(u32, 0xffff0000), frame.pixels[4 * frame.width]);
}

test "kitty unicode placeholders paint their cell of a virtual placement" {
    const Ring = @import("circbuffer.zig");
    const a = std.testing.allocator;
    var ring = try Ring.CircBuffer.create(a, 4096);
    defer ring.destroy();
    ring.exact = true;
    var vt = try Term.VtState.init(a, 4, 3, 20, ring.storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    vt.cell_px_w = 4;
    vt.cell_px_h = 4;
    const feed = struct {
        fn go(r: *Ring.CircBuffer, t: *Term.VtState, bytes: []const u8) void {
            Ring.append(r, bytes);
            r.drain(t.sink(), true);
        }
    }.go;
    // 2x1 image, red then blue: in 2x1 cells each cell shows one pixel; in
    // 1x1 cells (id 7) it is 4x2 pixels, centered vertically.
    feed(&ring, &vt, "\x1b_Ga=T,U=1,q=2,f=32,s=2,v=1,i=42,c=2,r=1;/wAA/wAA//8=\x1b\\");
    feed(&ring, &vt, "\x1b_Ga=T,U=1,q=2,f=32,s=2,v=1,i=7,c=1,r=1;/wAA/wAA//8=\x1b\\");
    // Row 0: both diacritics. Row 1: the column left out continues the
    // cell to the left. Row 2: the 1x1 placement.
    feed(&ring, &vt, "\x1b[38;5;42m\u{10EEEE}\u{305}\u{305}\u{10EEEE}\u{305}\u{30D}\r\n");
    feed(&ring, &vt, "\u{10EEEE}\u{305}\u{305}\u{10EEEE}\u{305}\r\n");
    feed(&ring, &vt, "\x1b[38;5;7m\u{10EEEE}\u{305}\u{305}\x1b[39m");
    var frame = try Frame.init(a, 16, 12);
    defer frame.deinit();
    const red: u32 = 0xffff0000;
    const blue: u32 = 0xff0000ff;
    const at = struct {
        fn px(f: *const Frame, x: u32, y: u32) u32 {
            return f.pixels[y * f.width + x];
        }
    }.px;
    // Not decoded yet: the cells draw nothing (and no tofu glyph).
    frame.render(&vt, 4, 4, null, 8);
    const bg = at(&frame, 1, 1);
    try std.testing.expect(bg != red and bg != blue);
    // The decode changes no cell; the rows must repaint anyway.
    vt.prepareImages();
    vt.clearDirty();
    frame.render(&vt, 4, 4, null, 8);
    try std.testing.expectEqual(red, at(&frame, 1, 1));
    try std.testing.expectEqual(blue, at(&frame, 5, 2));
    try std.testing.expectEqual(red, at(&frame, 3, 5));
    try std.testing.expectEqual(blue, at(&frame, 6, 6));
    // 1x1 cell: 4x2 image at y 1..2 of the 4-pixel cell.
    try std.testing.expectEqual(bg, at(&frame, 1, 8));
    try std.testing.expectEqual(red, at(&frame, 1, 9));
    try std.testing.expectEqual(blue, at(&frame, 3, 10));
    try std.testing.expectEqual(bg, at(&frame, 1, 11));
    // Columns past the placement stay clear.
    try std.testing.expectEqual(bg, at(&frame, 9, 1));
}

test "detected URLs are underlined, also on rows whose cells did not change" {
    const Ring = @import("circbuffer.zig");
    const a = std.testing.allocator;
    var ring = try Ring.CircBuffer.create(a, 4096);
    defer ring.destroy();
    ring.exact = true;
    var vt = try Term.VtState.init(a, 12, 3, 20, ring.storage);
    defer vt.deinit();
    vt.flags.cursor_visible = false;
    const feed = struct {
        fn go(r: *Ring.CircBuffer, t: *Term.VtState, bytes: []const u8) void {
            Ring.append(r, bytes);
            r.drain(t.sink(), true);
        }
    }.go;
    const at = struct {
        fn px(f: *const Frame, x: u32, y: u32) u32 {
            return f.pixels[y * f.width + x];
        }
    }.px;
    // 4x8 cells: without a font a glyph fills the cell's interior, so the
    // underline (6 px down) shows alone in each cell's first pixel column.
    var frame = try Frame.init(a, 48, 24);
    defer frame.deinit();
    feed(&ring, &vt, "abcdefghijklmnop");
    frame.render(&vt, 4, 8, null, 8);
    const bg = at(&frame, 0, 0);
    try std.testing.expectEqual(bg, at(&frame, 0, 8 + 6));
    vt.clearDirty();
    // Rewriting the soft-wrapped row 0 makes the untouched row 1 part of a URL.
    feed(&ring, &vt, "\x1b[1;1Hzzz http://a");
    frame.render(&vt, 4, 8, null, 8);
    try std.testing.expectEqual(bg, at(&frame, 0, 6));
    try std.testing.expect(at(&frame, 4 * 4, 6) != bg);
    try std.testing.expect(at(&frame, 0, 8 + 6) != bg);
    try std.testing.expect(at(&frame, 3 * 4, 8 + 6) != bg);
    try std.testing.expectEqual(bg, at(&frame, 4 * 4, 8 + 6));
}
