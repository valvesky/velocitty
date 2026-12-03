//! Plain-text URL detection on the visible screen: `http://`, `https://`
//! and scheme-less `www.` runs, followed across soft-wrapped rows. Spans are
//! inclusive linear cell indices (`row * cols + col`) over the view, so a
//! wrapped URL is one span. The renderer keeps the last frame's spans and
//! rescans only the logical lines that changed (`update`).

const std = @import("std");
const Term = @import("vt.zig");
const Uri = @import("uri.zig");

pub const Span = struct {
    lo: u32,
    hi: u32,

    pub fn contains(self: Span, i: u32) bool {
        return i >= self.lo and i <= self.hi;
    }
};

/// Every URL on screen, sorted by `lo`. URLs past `max` are not tracked.
pub const Set = struct {
    pub const max = 256;
    spans: [max]Span = undefined,
    n: u16 = 0,

    pub fn slice(self: *const Set) []const Span {
        return self.spans[0..self.n];
    }

    /// The span covering cell `i`, if any.
    pub fn at(self: *const Set, i: u32) ?Span {
        for (self.slice()) |s| {
            if (s.lo > i) return null;
            if (s.hi >= i) return s;
        }
        return null;
    }

    /// Per row, a hash of the columns covered; 0 when none. A row's value
    /// changes whenever its underlines would. `out.len` rows.
    pub fn rowSigs(self: *const Set, cols: u16, out: []u32) void {
        @memset(out, 0);
        for (self.slice()) |s| {
            var r = s.lo / cols;
            const last = @min(s.hi / cols, out.len -| 1);
            while (r <= last and r < out.len) : (r += 1) {
                const r0 = r * cols;
                const a = @max(s.lo, r0) - r0;
                const b = @min(s.hi, r0 + cols - 1) - r0;
                out[r] = (out[r] *% 0x9E3779B1) ^ ((a << 16) | b) +% 1;
            }
        }
    }
};

/// What a click on a cell opens: its OSC 8 target, else the URL detected
/// in the text there (written to `buf`).
pub fn targetAt(screen: *const Term.VtState, col: u16, row: u16, buf: []u8) ?[]const u8 {
    if (hyperlinkAt(screen, col, row)) |uri| return uri;
    return url(screen, find(screen, col, row) orelse return null, buf);
}

fn hyperlinkAt(screen: *const Term.VtState, col: u16, row: u16) ?[]const u8 {
    if (col >= screen.cols or row >= screen.rows) return null;
    const st = screen.styleOf(screen.cell(row, col));
    return screen.hyperlinks.get(st.linkId() orelse return null);
}


/// The view as code points by linear index, rows joined.
const View = struct {
    screen: *const Term.VtState,
    cols: u16,

    fn cp(self: View, i: u32) u21 {
        const line = self.screen.rowCells(@intCast(i / self.cols));
        const c = i % self.cols;
        return if (c < line.len) line[c].codepoint else 0;
    }

    fn wrapped(self: View, row: u16) bool {
        return self.screen.gridConst().viewRowWrapped(row);
    }
};

pub fn scan(screen: *const Term.VtState, out: *Set) void {
    out.n = 0;
    const cols = screen.cols;
    const rows = screen.rows;
    if (cols == 0 or rows == 0) return;
    const v = View{ .screen = screen, .cols = cols };
    var r: u16 = 0;
    while (r < rows) {
        const r0 = r;
        while (r + 1 < rows and v.wrapped(r)) r += 1;
        r += 1;
        if (!scanLogical(v, r0, r, out)) return;
    }
}

/// `scan`'s result from the last frame's: `prev` moved up by `scroll` rows
/// (negative: down) and every logical line holding a dirty row rescanned;
/// the rest keep their spans. `dirty` (one per view row, scratch that
/// `update` adds to) marks rows whose cells changed since `prev`;
/// `old_wraps` holds each row's wrap flag then (after the same shift).
/// `update` adds the rows a changed wrap flag regroups, the rows a scroll
/// brought in and the lines whose URL a scroll cut. Equal to `scan` as long
/// as `prev` was (a full `prev` falls back to `scan`).
pub fn update(screen: *const Term.VtState, prev: *const Set, scroll: i32, dirty: []bool, old_wraps: []const bool, out: *Set) void {
    const cols = screen.cols;
    const rows = screen.rows;
    if (prev.n == Set.max or dirty.len < rows or old_wraps.len < rows) return scan(screen, out);
    out.n = 0;
    if (cols == 0 or rows == 0) return;
    for (0..rows) |i| {
        if (screen.gridConst().viewRowWrapped(@intCast(i)) == old_wraps[i]) continue;
        dirty[i] = true;
        if (i + 1 < rows) dirty[i + 1] = true;
    }
    const total: i64 = @as(i64, rows) * cols;
    // Rows no shifted row covers came from outside the old view.
    const k: u32 = @intCast(@min(@abs(scroll), rows));
    if (scroll > 0) @memset(dirty[rows - k .. rows], true);
    if (scroll < 0) @memset(dirty[0..k], true);
    // Moving up, the new top row loses the row above it: if that wrapped
    // into it, its line now starts here, where a URL may begin.
    if (scroll > 0) dirty[0] = true;
    // Shifted spans; one the edge cut leaves its line to the rescan.
    var carried: [Set.max]Span = undefined;
    var nc: usize = 0;
    const delta: i64 = @as(i64, scroll) * cols;
    for (prev.slice()) |sp| {
        const lo = @as(i64, sp.lo) - delta;
        const hi = @as(i64, sp.hi) - delta;
        if (hi < 0 or lo >= total) continue;
        if (lo < 0 or hi >= total) {
            dirty[@intCast(@divTrunc(std.math.clamp(lo, 0, total - 1), cols))] = true;
            dirty[@intCast(@divTrunc(std.math.clamp(hi, 0, total - 1), cols))] = true;
            continue;
        }
        carried[nc] = .{ .lo = @intCast(lo), .hi = @intCast(hi) };
        nc += 1;
    }
    const v = View{ .screen = screen, .cols = cols };
    var ci: usize = 0;
    var r: u16 = 0;
    while (r < rows) {
        const r0 = r;
        var any = dirty[r];
        while (r + 1 < rows and v.wrapped(r)) {
            r += 1;
            any = any or dirty[r];
        }
        r += 1;
        const lo = @as(u32, r0) * cols;
        const end = @as(u32, r) * cols;
        while (ci < nc and carried[ci].lo < lo) ci += 1;
        if (any) {
            if (!scanLogical(v, r0, r, out)) return;
            while (ci < nc and carried[ci].lo < end) ci += 1;
            continue;
        }
        while (ci < nc and carried[ci].lo < end) : (ci += 1) {
            // A span reaching past the line belongs to an old grouping,
            // which a changed wrap flag (a dirty row) would have redone.
            if (carried[ci].hi >= end) continue;
            if (out.n == Set.max) return;
            out.spans[out.n] = carried[ci];
            out.n += 1;
        }
    }
}

/// The URL under (`col`, `row`), scanning only its logical line. Null for a
/// URL that runs past the bottom of the view (scrolled back mid-URL): only
/// part of it is on screen, and opening that part opens the wrong page.
pub fn find(screen: *const Term.VtState, col: u16, row: u16) ?Span {
    const cols = screen.cols;
    const rows = screen.rows;
    if (cols == 0 or rows == 0 or col >= cols or row >= rows) return null;
    const v = View{ .screen = screen, .cols = cols };
    var r0 = row;
    while (r0 > 0 and v.wrapped(r0 - 1)) r0 -= 1;
    var r1 = row;
    while (r1 + 1 < rows and v.wrapped(r1)) r1 += 1;
    var set: Set = .{};
    _ = scanLogical(v, r0, r1 + 1, &set);
    const span = set.at(@as(u32, row) * cols + col) orelse return null;
    if (span.hi == @as(u32, rows) * cols - 1 and v.wrapped(rows - 1)) return null;
    return span;
}

/// The address to open for a detected span: its text, with `http://` put
/// before a scheme-less `www.` one.
pub fn url(screen: *const Term.VtState, span: Span, buf: []u8) ?[]const u8 {
    const v = View{ .screen = screen, .cols = screen.cols };
    if (v.cp(span.lo) != 'w') return text(screen, span, buf);
    const scheme = "http://";
    if (buf.len < scheme.len) return null;
    @memcpy(buf[0..scheme.len], scheme);
    const rest = text(screen, span, buf[scheme.len..]) orelse return null;
    return buf[0 .. scheme.len + rest.len];
}

/// The span's text (ASCII by construction).
pub fn text(screen: *const Term.VtState, span: Span, buf: []u8) ?[]const u8 {
    const n = span.hi - span.lo + 1;
    if (n > buf.len) return null;
    const v = View{ .screen = screen, .cols = screen.cols };
    var i: u32 = 0;
    while (i < n) : (i += 1) {
        const c = v.cp(span.lo + i);
        if (c >= 0x80) return null;
        buf[i] = @intCast(c);
    }
    return buf[0..n];
}

/// Rows [r0, r1) as one line. False once `out` is full. Each row slice is
/// searched for an 'h' or 'w' directly; only candidates go through `View.cp`.
fn scanLogical(v: View, r0: u16, r1: u16, out: *Set) bool {
    const cols: u32 = v.cols;
    const lo = @as(u32, r0) * cols;
    const end = @as(u32, r1) * cols;
    var i = lo;
    while (i < end) {
        const r: u16 = @intCast(i / cols);
        const base = @as(u32, r) * cols;
        const line = v.screen.rowCells(r);
        var c = i - base;
        while (c < line.len and line[c].codepoint != 'h' and line[c].codepoint != 'w') c += 1;
        if (c >= line.len) {
            i = base + cols;
            continue;
        }
        const at = base + c;
        const span = if (at > lo and !boundary(v.cp(at - 1))) null else urlAt(v, at, end);
        if (span) |s| {
            if (out.n == Set.max) return false;
            out.spans[out.n] = s;
            out.n += 1;
            i = s.hi + 1;
        } else i = at + 1;
    }
    return true;
}

/// Whether a URL may start right after `cp`: not inside a word, a host
/// name (`x.www.y`), a path or an address.
fn boundary(cp: u21) bool {
    return !isWordChar(cp) and cp != '.' and cp != '/' and cp != '@' and cp != '-';
}

/// The URL starting at `at` (an 'h' or 'w'), within [at, end).
fn urlAt(v: View, at: u32, end: u32) ?Span {
    var j: u32 = undefined;
    if (v.cp(at) == 'w') {
        // `www.` then a host with a dot of its own: `www.example.com`.
        if (at + 4 > end or !matches(v, at, "www.")) return null;
        j = at + 4;
        var dot = false;
        var host_len: u32 = 0;
        while (j < end) : (j += 1) {
            const c = v.cp(j);
            if (c < 0x80 and (std.ascii.isAlphanumeric(@intCast(c)) or c == '-')) {
                host_len += 1;
            } else if (c == '.' and host_len != 0) {
                if (j + 1 < end and isWordChar(v.cp(j + 1))) dot = true;
            } else break;
        }
        if (!dot) return null;
        j = at + 4;
    } else {
        if (at + 7 > end or !matches(v, at, "http")) return null;
        j = at + 4;
        if (v.cp(j) == 's') j += 1;
        if (j + 3 > end or !matches(v, j, "://")) return null;
        j += 3;
    }
    const body = j;
    // Bracket depth over the body, for trimming unmatched closers.
    var paren: i32 = 0;
    var bracket: i32 = 0;
    while (j < end) : (j += 1) {
        const c = v.cp(j);
        if (!isUrlChar(c)) break;
        switch (c) {
            '(' => paren += 1,
            ')' => paren -= 1,
            '[' => bracket += 1,
            ']' => bracket -= 1,
            else => {},
        }
    }
    // Drop trailing punctuation and closers with no opener before them.
    // The depths always cover [body, e).
    var e = j;
    while (e > body) {
        const drop = switch (v.cp(e - 1)) {
            '.', ',', ';', ':', '!', '?', '\'', '"', '*' => true,
            ')' => paren + 1 <= 0,
            ']' => bracket + 1 <= 0,
            else => false,
        };
        if (!drop) break;
        switch (v.cp(e - 1)) {
            ')' => paren += 1,
            ']' => bracket += 1,
            else => {},
        }
        e -= 1;
    }
    if (e == body) return null;
    return .{ .lo = at, .hi = e - 1 };
}

fn matches(v: View, i: u32, s: []const u8) bool {
    for (s, 0..) |ch, k| {
        if (v.cp(i + @as(u32, @intCast(k))) != ch) return false;
    }
    return true;
}

fn isWordChar(cp: u21) bool {
    return cp < 0x80 and (std.ascii.isAlphanumeric(@intCast(cp)) or cp == '_');
}

fn isUrlChar(cp: u21) bool {
    return cp < 0x80 and Uri.isByte(@intCast(cp));
}

fn put(vt: *Term.VtState, s: []const u8) void {
    vt.feedText(s);
}

fn expectUrl(vt: *const Term.VtState, col: u16, row: u16, want: ?[]const u8) !void {
    var buf: [512]u8 = undefined;
    const span = find(vt, col, row) orelse {
        if (want) |w| {
            std.debug.print("no URL at {d},{d}; want {s}\n", .{ col, row, w });
            return error.TestExpectedEqual;
        }
        return;
    };
    const got = text(vt, span, &buf) orelse return error.TestUnexpectedResult;
    try std.testing.expectEqualStrings(want orelse return error.TestUnexpectedResult, got);
}

test "finds http and https URLs and trims trailing punctuation" {
    var vt = try Term.VtState.init(std.testing.allocator, 60, 3, 4);
    defer vt.deinit();
    put(&vt, "see https://example.com/a?b=1. ok\r\n");
    put(&vt, "(http://x.org/wiki/Foo_(bar)) xhttp://no\r\n");
    put(&vt, "ftp://nope http:// https://");
    try expectUrl(&vt, 4, 0, "https://example.com/a?b=1");
    try expectUrl(&vt, 28, 0, "https://example.com/a?b=1");
    try expectUrl(&vt, 29, 0, null);
    try expectUrl(&vt, 0, 0, null);
    try expectUrl(&vt, 1, 1, "http://x.org/wiki/Foo_(bar)");
    try expectUrl(&vt, 0, 1, null);
    try expectUrl(&vt, 28, 1, null);
    try expectUrl(&vt, 32, 1, null);
    try expectUrl(&vt, 0, 2, null);
    try expectUrl(&vt, 11, 2, null);
    try expectUrl(&vt, 19, 2, null);
}

test "URLs follow soft wraps but not hard line breaks" {
    var vt = try Term.VtState.init(std.testing.allocator, 20, 4, 4);
    defer vt.deinit();
    put(&vt, "go: https://login.tailscale.com/a/1 x\r\n");
    put(&vt, "http://a.b\r\nc");
    try expectUrl(&vt, 4, 0, "https://login.tailscale.com/a/1");
    try expectUrl(&vt, 10, 1, "https://login.tailscale.com/a/1");
    try expectUrl(&vt, 14, 1, "https://login.tailscale.com/a/1");
    try expectUrl(&vt, 16, 1, null);
    try expectUrl(&vt, 0, 2, "http://a.b");
    try expectUrl(&vt, 0, 3, null);

    var set: Set = .{};
    scan(&vt, &set);
    try std.testing.expectEqual(@as(u16, 2), set.n);
    try std.testing.expectEqual(@as(u32, 4), set.spans[0].lo);
    try std.testing.expectEqual(@as(u32, 20 + 14), set.spans[0].hi);
    var sigs: [4]u32 = undefined;
    set.rowSigs(20, &sigs);
    try std.testing.expect(sigs[0] != 0);
    try std.testing.expect(sigs[1] != 0);
    try std.testing.expect(sigs[2] != 0);
    try std.testing.expect(sigs[3] == 0);
    try std.testing.expect(sigs[0] != sigs[1]);
}

test "OSC 8 links keep their target per cell" {
    const Ring = @import("circbuffer.zig");
    var ring = try Ring.CircBuffer.create(std.testing.allocator, 4096);
    defer ring.destroy();
    ring.exact = true;
    var vt = try Term.VtState.init(std.testing.allocator, 30, 2, 4);
    defer vt.deinit();
    ring.feedAll(vt.sink(), "\x1b]8;id=a;https://one.example/\x1b\\one\x1b]8;;\x1b\\ two " ++
        "\x1b]8;;file://box/tmp/x\x07three\x1b]8;;\x07");
    try std.testing.expectEqualStrings("https://one.example/", hyperlinkAt(&vt, 0, 0).?);
    try std.testing.expectEqualStrings("https://one.example/", hyperlinkAt(&vt, 2, 0).?);
    try std.testing.expect(hyperlinkAt(&vt, 3, 0) == null);
    try std.testing.expect(hyperlinkAt(&vt, 5, 0) == null);
    try std.testing.expectEqualStrings("file://box/tmp/x", hyperlinkAt(&vt, 8, 0).?);
    try std.testing.expect(vt.styleOf(vt.cell(0, 0)).attrs.link);
    try std.testing.expect(!vt.styleOf(vt.cell(0, 3)).attrs.link);
}

test "trailing closers trim in one pass and cut-off URLs do not open" {
    const Ring = @import("circbuffer.zig");
    var ring = try Ring.CircBuffer.create(std.testing.allocator, 4096);
    defer ring.destroy();
    ring.exact = true;
    var vt = try Term.VtState.init(std.testing.allocator, 20, 2, 8);
    defer vt.deinit();
    ring.feedAll(vt.sink(), "http://a))]])\r\nhttp://(b)]");
    try expectUrl(&vt, 0, 0, "http://a");
    try expectUrl(&vt, 0, 1, "http://(b)");
    // A URL wrapped over three rows, viewed with its last row off screen.
    ring.feedAll(vt.sink(), "\r\nhttps://example.org/xxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\r\n");
    vt.viewScroll(2);
    try std.testing.expect(vt.gridConst().viewRowWrapped(1));
    try expectUrl(&vt, 0, 0, null);
    var set: Set = .{};
    scan(&vt, &set);
    try std.testing.expectEqual(@as(u16, 1), set.n);
}


test "www. URLs need a dotted host and open as http" {
    var vt = try Term.VtState.init(std.testing.allocator, 60, 3, 4);
    defer vt.deinit();
    put(&vt, "see www.example.com/a. and (www.x.org) ok\r\n");
    put(&vt, "www.nodot x.www.y.com a/www.b.com www. http://www.z.io\r\n");
    try expectUrl(&vt, 4, 0, "www.example.com/a");
    try expectUrl(&vt, 28, 0, "www.x.org");
    try expectUrl(&vt, 0, 1, null);
    try expectUrl(&vt, 14, 1, null);
    try expectUrl(&vt, 24, 1, null);
    try expectUrl(&vt, 34, 1, null);
    try expectUrl(&vt, 39, 1, "http://www.z.io");
    var buf: [64]u8 = undefined;
    const span = find(&vt, 4, 0).?;
    try std.testing.expectEqualStrings("http://www.example.com/a", url(&vt, span, &buf).?);
    const plain = find(&vt, 39, 1).?;
    try std.testing.expectEqualStrings("http://www.z.io", url(&vt, plain, &buf).?);
}

test "update carries spans through edits and scrolls exactly like scan" {
    const Ring = @import("circbuffer.zig");
    const gpa = std.testing.allocator;
    var ring = try Ring.CircBuffer.create(gpa, 4096);
    defer ring.destroy();
    ring.exact = true;
    const cols = 16;
    const rows = 6;
    var vt = try Term.VtState.init(gpa, cols, rows, 32);
    defer vt.deinit();
    var prng = std.Random.DefaultPrng.init(0x1ce);
    const rand = prng.random();
    const pieces = [_][]const u8{
        "http://a.b/c ", "www.ex.com ", "https://long.example/path/x ", "xx ", ")", "\r\n", "\r\n", "\r\n",
        "https://r.e/?to=", "www.in.side ", "abcdefgh", "\x1b[H", "\x1b[3;5H", "\x1b[K", "\x1b[2J",
        "\x1b[L", "\x1b[M", "\x1b[2S", "\x1b[T", "\x1b[@", "\x1b[P", "www.", "http", "://q.r ",
        "\x1b[?1049h", "\x1b[?1049l",
    };
    const Snap = struct {
        cells: [cols * rows]Term.Cell = undefined,
        wraps: [rows]bool = undefined,

        fn take(self: *@This(), t: *const Term.VtState) void {
            for (0..rows) |r| {
                @memcpy(self.cells[r * cols ..][0..cols], t.rowCells(@intCast(r)));
                self.wraps[r] = t.gridConst().viewRowWrapped(@intCast(r));
            }
        }

        fn row(self: *const @This(), r: usize) []const u64 {
            return @ptrCast(self.cells[r * cols ..][0..cols]);
        }

        /// What the renderer compares row `r` against after shifting its
        /// snapshot by `scroll`: the moved row, or the stale one a scroll
        /// leaves in place (`shiftPrev`); flags of exposed rows read false
        /// (`shiftRows`).
        fn src(r: usize, scroll: i32) ?usize {
            const s = @as(i32, @intCast(r)) + scroll;
            return if (s >= 0 and s < rows) @intCast(s) else null;
        }
    };
    var prev: Set = .{};
    scan(&vt, &prev);
    var snap: Snap = .{};
    snap.take(&vt);
    var step: usize = 0;
    while (step < 20000) : (step += 1) {
        var k = rand.intRangeAtMost(usize, 1, 3);
        while (k > 0) : (k -= 1) ring.feedAll(vt.sink(), pieces[rand.uintLessThan(usize, pieces.len)]);
        if (rand.uintLessThan(u8, 6) == 0) vt.viewScroll(rand.intRangeAtMost(i32, -3, 3));
        // The scroll the renderer would guess: the shift matching most rows
        // (as `scrollDelta`), sometimes a wrong one, which must not matter.
        var scroll: i32 = 0;
        var best: usize = 0;
        var s: i32 = -(rows - 1);
        while (s < rows) : (s += 1) {
            var hits: usize = 0;
            for (0..rows) |r| {
                const from = Snap.src(r, s) orelse continue;
                if (std.mem.eql(u64, @ptrCast(vt.rowCells(@intCast(r))), snap.row(from))) hits += 1;
            }
            if (hits > best or (hits == best and @abs(s) < @abs(scroll))) {
                best = hits;
                scroll = s;
            }
        }
        if (rand.uintLessThan(u8, 5) == 0) scroll = rand.intRangeAtMost(i32, -2, 2);
        var dirty: [rows]bool = undefined;
        var old_wraps: [rows]bool = undefined;
        for (0..rows) |r| {
            const from = Snap.src(r, scroll);
            const cells_from = if (from) |f| snap.row(f) else snap.row(r);
            old_wraps[r] = if (from) |f| snap.wraps[f] else false;
            dirty[r] = !std.mem.eql(u64, @ptrCast(vt.rowCells(@intCast(r))), cells_from);
        }
        var got: Set = .{};
        update(&vt, &prev, scroll, &dirty, &old_wraps, &got);
        var want: Set = .{};
        scan(&vt, &want);
        try std.testing.expectEqualSlices(Span, want.slice(), got.slice());
        prev = got;
        snap.take(&vt);
    }
}

test "a full link table frees targets no cell shows, even with their styles alive" {
    const Hyperlinks = @import("hyperlinks.zig");
    const Ring = @import("circbuffer.zig");
    const gpa = std.testing.allocator;
    var ring = try Ring.CircBuffer.create(gpa, 4096);
    defer ring.destroy();
    ring.exact = true;
    var vt = try Term.VtState.init(gpa, 30, 2, 4);
    defer vt.deinit();
    var i: usize = 0;
    while (i < Hyperlinks.Table.min_entries) : (i += 1) {
        var buf: [64]u8 = undefined;
        ring.feedAll(vt.sink(), std.fmt.bufPrint(&buf, "\x1b]8;;http://{d}\x1b\\x\x1b]8;;\x1b\\", .{i}) catch unreachable);
    }
    try std.testing.expectEqual(@as(usize, Hyperlinks.Table.min_entries), vt.hyperlinks.live());
    // Erased: the styles stay interned, the cells are gone.
    ring.feedAll(vt.sink(), "\x1b[2J\x1b[3J\x1b[H\x1b]8;;http://fresh\x1b\\y\x1b]8;;\x1b\\");
    try std.testing.expectEqualStrings("http://fresh", hyperlinkAt(&vt, 0, 0).?);
    // Stale cells left in the line ring still count: a few, never most.
    try std.testing.expect(vt.hyperlinks.live() < Hyperlinks.Table.min_entries / 8);
}
