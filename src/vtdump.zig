//! Text dumps of a terminal's screen, for tests that compare two terminals
//! or a terminal against an expected screen.

const std = @import("std");
const VtState = @import("vt.zig").VtState;
const Grid = @import("grid.zig");
const Cell = Grid.Cell;
const Style = Grid.Style;
const Attrs = Grid.Attrs;
const Scheme = Grid.Scheme;
const Color = Grid.Color;
const Clusters = Grid.Clusters;

/// The screen's text, rows joined by newlines.
pub fn text(self: *const VtState, allocator: std.mem.Allocator) std.mem.Allocator.Error![]u8 {
    var out: std.ArrayList(u8) = .empty;
    errdefer out.deinit(allocator);
    var y: u16 = 0;
    while (y < self.rows) : (y += 1) {
        if (y != 0) try out.append(allocator, '\n');
        for (self.rowCells(y)) |c| {
            var one: u32 = undefined;
            // A cluster is all its code points, in one cell.
            for (self.styles.text(c, &one)) |v| {
                const cp: u21 = if (v == 0) ' ' else @intCast(v);
                var buf: [4]u8 = undefined;
                const n = std.unicode.utf8Encode(cp, &buf) catch {
                    try out.append(allocator, '?');
                    continue;
                };
                try out.appendSlice(allocator, buf[0..n]);
            }
        }
    }
    return out.toOwnedSlice(allocator);
}

/// `U+XXXX` for a cell; a cluster as `U+XXXX+YYYY+...`.
fn cellName(self: *const VtState, c: Cell, buf: []u8) []const u8 {
    var one: u32 = undefined;
    var w: std.Io.Writer = .fixed(buf);
    for (self.styles.text(c, &one), 0..) |v, i| {
        w.print("{s}{X:0>4}", .{ if (i == 0) "U+" else "+", v }) catch break;
    }
    return w.buffered();
}

/// One line per cell that is not a default blank: row, column, code
/// points, fg, bg and attribute letters.
pub fn cells(self: *const VtState, allocator: std.mem.Allocator) std.mem.Allocator.Error![]u8 {
    var out: std.ArrayList(u8) = .empty;
    errdefer out.deinit(allocator);
    var y: u16 = 0;
    while (y < self.rows) : (y += 1) {
        const line = self.rowCells(y);
        var x: u16 = 0;
        while (x < self.cols) : (x += 1) {
            const c = line[x];
            const st = self.styleOf(c);
            if (cellIsBlank(self.scheme, c, st)) continue;
            var attr_buf: [9]u8 = undefined;
            const attrs = attrLetters(st.attrs, &attr_buf);
            var name_buf: [8 * Clusters.max_len]u8 = undefined;
            var buf: [96 + name_buf.len]u8 = undefined;
            const n = std.fmt.bufPrint(&buf, "{d} {d} {s} #{x:0>2}{x:0>2}{x:0>2} #{x:0>2}{x:0>2}{x:0>2} {s}\n", .{
                y,
                x,
                cellName(self, c, &name_buf),
                st.fg.r,
                st.fg.g,
                st.fg.b,
                st.bg.r,
                st.bg.g,
                st.bg.b,
                attrs,
            }) catch unreachable;
            try out.appendSlice(allocator, n);
        }
    }
    return out.toOwnedSlice(allocator);
}

fn cellIsBlank(scheme: Scheme, c: Cell, st: Style) bool {
    if (c.codepoint != ' ' and c.codepoint != 0) return false;
    if (!sameRgb(st.fg, scheme.fg) or !sameRgb(st.bg, scheme.bg)) return false;
    const z: Attrs = .{};
    return std.meta.eql(st.attrs, z);
}

fn attrLetters(a: Attrs, buf: *[9]u8) []const u8 {
    var n: usize = 0;
    if (a.bold) {
        buf[n] = 'B';
        n += 1;
    }
    if (a.dim) {
        buf[n] = 'D';
        n += 1;
    }
    if (a.italic) {
        buf[n] = 'I';
        n += 1;
    }
    if (a.underline != .none) {
        buf[n] = 'U';
        n += 1;
    }
    if (a.inverse) {
        buf[n] = 'R';
        n += 1;
    }
    if (a.hidden) {
        buf[n] = 'H';
        n += 1;
    }
    if (a.strikethrough) {
        buf[n] = 'S';
        n += 1;
    }
    if (a.blink) {
        buf[n] = 'K';
        n += 1;
    }
    if (a.link) {
        buf[n] = 'L';
        n += 1;
    }
    if (n == 0) {
        buf[0] = '-';
        return buf[0..1];
    }
    return buf[0..n];
}

fn sameRgb(a: Color, b: Color) bool {
    return a.r == b.r and a.g == b.g and a.b == b.b;
}
