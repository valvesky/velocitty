//! Plain-text URL detection on the visible screen: `http://`, `https://`
//! and scheme-less `www.` runs, followed across soft-wrapped rows. Spans are
//! inclusive linear cell indices (`row * cols + col`) over the view, so a
//! wrapped URL is one span. The renderer keeps the last frame's spans and
//! rescans only the logical lines that changed (`update`).

const std = @import("std");
const Term = @import("vt.zig");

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

/// OSC 8 hyperlink targets by id (1-based; 0 is "none"). A cell's style
/// carries its id in `Style.image` while `attrs.link` is set. When the table
/// is full, `intern` frees every id no cell refers to and reuses it (a dead
/// style may still name a reused id: harmless, it only carries the number).
pub const Table = struct {
    /// Entries allowed at first; doubles while collections free too little.
    pub const min_entries = 4096;
    pub const max_entries = 1 << 16;
    pub const max_bytes = 8 << 20;
    pub const max_uri = 8192;
    /// Interns refused without collecting after a collection freed nothing.
    const cooldown_len = 256;

    /// `uris[id - 1]`; an empty slice is a free id.
    uris: std.ArrayListUnmanaged([]u8) = .empty,
    map: std.StringHashMapUnmanaged(u24) = .empty,
    free: std.ArrayListUnmanaged(u24) = .empty,
    bytes: usize = 0,
    limit: usize = min_entries,
    cooldown: u16 = 0,

    pub fn deinit(self: *Table, allocator: std.mem.Allocator) void {
        for (self.uris.items) |u| if (u.len != 0) allocator.free(u);
        self.uris.deinit(allocator);
        self.map.deinit(allocator);
        self.free.deinit(allocator);
        self.* = .{};
    }

    pub fn get(self: *const Table, id: u24) ?[]const u8 {
        if (id == 0 or id > self.uris.items.len) return null;
        const u = self.uris.items[id - 1];
        return if (u.len == 0) null else u;
    }

    fn live(self: *const Table) usize {
        return self.uris.items.len - self.free.items.len;
    }

    fn full(self: *const Table, len: usize) bool {
        return self.live() >= self.limit or self.bytes + len > max_bytes;
    }

    /// The id for `uri`, adding it if new. 0 when it cannot be stored (too
    /// long, control bytes, out of memory or the table full of live links).
    /// `styles` reaches the cells still in use; `keep` is one more id.
    pub fn intern(self: *Table, allocator: std.mem.Allocator, uri: []const u8, styles: *const Term.Styles, keep: u24) u24 {
        if (uri.len == 0 or uri.len > max_uri) return 0;
        for (uri) |b| if (b < 0x20 or b == 0x7F) return 0;
        if (self.map.get(uri)) |id| return id;
        if (self.full(uri.len)) {
            // A collection walks every cell: after a fruitless one, wait.
            if (self.cooldown != 0) {
                self.cooldown -= 1;
                return 0;
            }
            self.collect(allocator, styles, keep);
            if (self.live() * 2 > self.limit) self.limit = @min(self.limit * 2, max_entries);
            if (self.full(uri.len)) {
                self.cooldown = cooldown_len;
                return 0;
            }
        }
        const owned = allocator.dupe(u8, uri) catch return 0;
        const reuse = self.free.items.len != 0;
        const id: u24 = if (reuse) self.free.items[self.free.items.len - 1] else blk: {
            self.uris.append(allocator, &.{}) catch {
                allocator.free(owned);
                return 0;
            };
            break :blk @intCast(self.uris.items.len);
        };
        self.map.put(allocator, owned, id) catch {
            allocator.free(owned);
            if (!reuse) _ = self.uris.pop();
            return 0;
        };
        if (reuse) _ = self.free.pop();
        self.uris.items[id - 1] = owned;
        self.bytes += owned.len;
        return id;
    }

    /// Free every id no cell of either grid (screen and history) refers to.
    fn collect(self: *Table, allocator: std.mem.Allocator, styles: *const Term.Styles, keep: u24) void {
        const n = self.uris.items.len;
        var used = std.DynamicBitSetUnmanaged.initEmpty(allocator, n + 1) catch return;
        defer used.deinit(allocator);
        used.set(@min(keep, n));
        const list = styles.list.items;
        for (styles.roots) |root| {
            for (root.cells) |c| markStyle(&used, list, c.style, n);
            for (root.tail) |t| markStyle(&used, list, @as(Term.Cell, @bitCast(t)).style, n);
        }
        for (self.uris.items, 1..) |*u, id| {
            if (u.len == 0 or used.isSet(id)) continue;
            self.free.append(allocator, @intCast(id)) catch return;
            _ = self.map.remove(u.*);
            self.bytes -= u.len;
            allocator.free(u.*);
            u.* = &.{};
        }
    }

    inline fn markStyle(used: *std.DynamicBitSetUnmanaged, list: []const Term.Style, id: Term.StyleId, n: usize) void {
        if (id >= list.len) return;
        const st = list[id];
        if (st.attrs.link and st.image <= n) used.set(st.image);
    }
};

/// What a cell links to: its OSC 8 target, else nothing.
pub fn hyperlinkAt(screen: *const Term.Screen, col: u16, row: u16) ?[]const u8 {
    if (col >= screen.cols or row >= screen.rows) return null;
    const st = screen.styleOf(screen.cell(row, col));
    if (!st.attrs.link) return null;
    return screen.hyperlinks.get(st.image);
}

/// What clicking `uri` may hand to the desktop opener, in `buf`, or null:
/// - only http, https, ftp, file and mailto (no `.desktop`-style or custom
///   scheme handlers);
/// - only RFC 3986 characters, so nothing splits into extra arguments
///   when an opener expands it unquoted;
/// - `file://` only when its host is this machine (`host`, non-empty):
///   an empty or `localhost` host is what a remote shell prints too, and
///   then names a different machine's file;
/// - `mailto:` without its query (`?attach=...`, prefilled bodies).
/// The caller still vets a `file:` target with `fileTarget`.
pub fn openTarget(uri: []const u8, host: []const u8, buf: []u8) ?[]const u8 {
    for (uri) |b| if (!isUriByte(b)) return null;
    const colon = std.mem.indexOfScalar(u8, uri, ':') orelse return null;
    const scheme = uri[0..colon];
    if (std.ascii.eqlIgnoreCase(scheme, "http") or std.ascii.eqlIgnoreCase(scheme, "https") or
        std.ascii.eqlIgnoreCase(scheme, "ftp")) return uri;
    if (std.ascii.eqlIgnoreCase(scheme, "mailto")) {
        return uri[0 .. std.mem.indexOfScalar(u8, uri, '?') orelse uri.len];
    }
    if (!std.ascii.eqlIgnoreCase(scheme, "file")) return null;
    const prefix = "file://";
    if (uri.len < prefix.len or !std.mem.eql(u8, uri[colon..prefix.len], "://")) return null;
    const rest = uri[prefix.len..];
    const slash = std.mem.indexOfScalar(u8, rest, '/') orelse return null;
    const h = rest[0..slash];
    if (host.len == 0 or !std.ascii.eqlIgnoreCase(h, host)) return null;
    const path = rest[slash..];
    if (prefix.len + path.len > buf.len) return null;
    @memcpy(buf[0..prefix.len], prefix);
    @memcpy(buf[prefix.len..][0..path.len], path);
    return buf[0 .. prefix.len + path.len];
}

/// The local path of a `file:///path` target (percent-decoded, in `buf`,
/// NUL-terminated), or null when it is not one or names a file type the
/// desktop may run rather than show. The caller refuses executable files.
pub fn fileTarget(target: []const u8, buf: []u8) ?[:0]const u8 {
    const prefix = "file://";
    if (target.len < prefix.len or !std.ascii.eqlIgnoreCase(target[0..prefix.len], prefix)) return null;
    var enc = target[prefix.len..];
    if (std.mem.indexOfAny(u8, enc, "?#")) |q| enc = enc[0..q];
    var n: usize = 0;
    var i: usize = 0;
    while (i < enc.len) : (i += 1) {
        if (n + 1 >= buf.len) return null;
        var b = enc[i];
        if (b == '%') {
            if (i + 2 >= enc.len) return null;
            b = std.fmt.parseInt(u8, enc[i + 1 .. i + 3], 16) catch return null;
            if (b == 0) return null;
            i += 2;
        }
        buf[n] = b;
        n += 1;
    }
    buf[n] = 0;
    const path = buf[0..n :0];
    const dot = std.mem.lastIndexOfScalar(u8, path, '.') orelse return path;
    if (std.mem.indexOfScalarPos(u8, path, dot, '/') != null) return path;
    const ext = path[dot + 1 ..];
    for ([_][]const u8{ "desktop", "appimage", "jar", "exe", "msi", "com", "bat", "cmd", "scr", "ps1", "vbs", "lnk", "run", "bin", "sh" }) |bad| {
        if (std.ascii.eqlIgnoreCase(ext, bad)) return null;
    }
    return path;
}

fn isUriByte(b: u8) bool {
    if (std.ascii.isAlphanumeric(b)) return true;
    return std.mem.indexOfScalar(u8, "-._~:/?#[]@!$&'()*+,;=%", b) != null;
}

/// The view as code points by linear index, rows joined.
const View = struct {
    screen: *const Term.Screen,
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

/// Scan the whole view.
pub fn scan(screen: *const Term.Screen, out: *Set) void {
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
/// (negative: down) and every logical line holding a `dirty` row rescanned;
/// the rest keep their spans. `dirty` (one per view row) marks rows whose
/// cells or wrap flag changed since `prev`; `update` adds the rows a
/// scroll brought in and the lines whose URL a scroll cut. Equal to `scan`
/// as long as `prev` was (a full `prev` falls back to `scan`).
pub fn update(screen: *const Term.Screen, prev: *const Set, scroll: i32, dirty: []bool, out: *Set) void {
    const cols = screen.cols;
    const rows = screen.rows;
    if (prev.n == Set.max or dirty.len < rows) return scan(screen, out);
    out.n = 0;
    if (cols == 0 or rows == 0) return;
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
pub fn find(screen: *const Term.Screen, col: u16, row: u16) ?Span {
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
pub fn url(screen: *const Term.Screen, span: Span, buf: []u8) ?[]const u8 {
    const v = View{ .screen = screen, .cols = screen.cols };
    if (v.cp(span.lo) != 'w') return text(screen, span, buf);
    const scheme = "http://";
    if (buf.len < scheme.len) return null;
    @memcpy(buf[0..scheme.len], scheme);
    const rest = text(screen, span, buf[scheme.len..]) orelse return null;
    return buf[0 .. scheme.len + rest.len];
}

/// The span's text (ASCII by construction).
pub fn text(screen: *const Term.Screen, span: Span, buf: []u8) ?[]const u8 {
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
    if (cp <= 0x20 or cp >= 0x7F) return false;
    return switch (@as(u8, @intCast(cp))) {
        '"', '<', '>', '\\', '^', '`', '{', '|', '}' => false,
        else => true,
    };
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
    var vt = try Term.VtState.init(std.testing.allocator, 60, 3, 4, &.{});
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
    var vt = try Term.VtState.init(std.testing.allocator, 20, 4, 4, &.{});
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

fn testFeed(ring: anytype, vt: *Term.VtState, bytes: []const u8) void {
    const Ring = @import("circbuffer.zig");
    var rest = bytes;
    while (rest.len != 0) {
        const n = @min(rest.len, 1024);
        Ring.append(ring, rest[0..n]);
        ring.drain(vt.sink(), true);
        rest = rest[n..];
    }
}

test "OSC 8 links keep their target per cell" {
    const Ring = @import("circbuffer.zig");
    var ring = try Ring.CircBuffer.create(std.testing.allocator, 4096);
    defer ring.destroy();
    ring.exact = true;
    var vt = try Term.VtState.init(std.testing.allocator, 30, 2, 4, ring.storage);
    defer vt.deinit();
    testFeed(&ring, &vt, "\x1b]8;id=a;https://one.example/\x1b\\one\x1b]8;;\x1b\\ two " ++
        "\x1b]8;;file://box/tmp/x\x07three\x1b]8;;\x07");
    try std.testing.expectEqualStrings("https://one.example/", hyperlinkAt(&vt, 0, 0).?);
    try std.testing.expectEqualStrings("https://one.example/", hyperlinkAt(&vt, 2, 0).?);
    try std.testing.expect(hyperlinkAt(&vt, 3, 0) == null);
    try std.testing.expect(hyperlinkAt(&vt, 5, 0) == null);
    try std.testing.expectEqualStrings("file://box/tmp/x", hyperlinkAt(&vt, 8, 0).?);
    try std.testing.expect(vt.styleOf(vt.cell(0, 0)).attrs.link);
    try std.testing.expect(!vt.styleOf(vt.cell(0, 3)).attrs.link);
}

test "a full link table frees targets no cell shows, even with their styles alive" {
    const Ring = @import("circbuffer.zig");
    const gpa = std.testing.allocator;
    var ring = try Ring.CircBuffer.create(gpa, 4096);
    defer ring.destroy();
    ring.exact = true;
    var vt = try Term.VtState.init(gpa, 30, 2, 4, ring.storage);
    defer vt.deinit();
    var i: usize = 0;
    while (i < Table.min_entries) : (i += 1) {
        var buf: [64]u8 = undefined;
        testFeed(&ring, &vt, std.fmt.bufPrint(&buf, "\x1b]8;;http://{d}\x1b\\x\x1b]8;;\x1b\\", .{i}) catch unreachable);
    }
    try std.testing.expectEqual(@as(usize, Table.min_entries), vt.hyperlinks.live());
    // Erased: the styles stay interned, the cells are gone.
    testFeed(&ring, &vt, "\x1b[2J\x1b[3J\x1b[H\x1b]8;;http://fresh\x1b\\y\x1b]8;;\x1b\\");
    try std.testing.expectEqualStrings("http://fresh", hyperlinkAt(&vt, 0, 0).?);
    // Stale cells left in the line ring still count: a few, never most.
    try std.testing.expect(vt.hyperlinks.live() < Table.min_entries / 8);
    try std.testing.expectEqual(@as(usize, Table.min_entries), vt.hyperlinks.uris.items.len);

    // Same target, same id; bad bytes are not stored.
    var t: Table = .{};
    defer t.deinit(gpa);
    const a = t.intern(gpa, "http://a", vt.styles, 0);
    try std.testing.expect(a != 0);
    try std.testing.expectEqual(a, t.intern(gpa, "http://a", vt.styles, 0));
    try std.testing.expectEqual(@as(u24, 0), t.intern(gpa, "http://\x01", vt.styles, 0));
}

test "trailing closers trim in one pass and cut-off URLs do not open" {
    const Ring = @import("circbuffer.zig");
    var ring = try Ring.CircBuffer.create(std.testing.allocator, 4096);
    defer ring.destroy();
    ring.exact = true;
    var vt = try Term.VtState.init(std.testing.allocator, 20, 2, 8, ring.storage);
    defer vt.deinit();
    testFeed(&ring, &vt, "http://a))]])\r\nhttp://(b)]");
    try expectUrl(&vt, 0, 0, "http://a");
    try expectUrl(&vt, 0, 1, "http://(b)");
    // A URL wrapped over three rows, viewed with its last row off screen.
    testFeed(&ring, &vt, "\r\nhttps://example.org/xxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\r\n");
    vt.viewScroll(2);
    try std.testing.expect(vt.gridConst().viewRowWrapped(1));
    try expectUrl(&vt, 0, 0, null);
    var set: Set = .{};
    scan(&vt, &set);
    try std.testing.expectEqual(@as(u16, 1), set.n);
}

test "open targets: schemes, URI bytes, file hosts, mailto queries" {
    var buf: [64]u8 = undefined;
    try std.testing.expectEqualStrings("https://x/a?b=1", openTarget("https://x/a?b=1", "box", &buf).?);
    try std.testing.expectEqualStrings("mailto:a@b", openTarget("mailto:a@b?attach=/etc/passwd", "box", &buf).?);
    try std.testing.expectEqualStrings("file:///tmp/a", openTarget("file://box/tmp/a", "box", &buf).?);
    try std.testing.expectEqualStrings("file:///tmp/a", openTarget("FILE://BOX/tmp/a", "box", &buf).?);
    try std.testing.expect(openTarget("file:///tmp/a", "box", &buf) == null);
    try std.testing.expect(openTarget("file://localhost/tmp/a", "box", &buf) == null);
    try std.testing.expect(openTarget("file://other/tmp/a", "box", &buf) == null);
    try std.testing.expect(openTarget("file://box/tmp/a", "", &buf) == null);
    try std.testing.expect(openTarget("javascript:alert(1)", "box", &buf) == null);
    try std.testing.expect(openTarget("ssh://h", "box", &buf) == null);
    try std.testing.expect(openTarget("-x", "box", &buf) == null);
    try std.testing.expect(openTarget("https://x/a b", "box", &buf) == null);
    try std.testing.expect(openTarget("https://x/\"", "box", &buf) == null);
    try std.testing.expect(openTarget("https://x/\xc3\xa9", "box", &buf) == null);

    var pbuf: [64]u8 = undefined;
    try std.testing.expectEqualStrings("/tmp/a b.txt", fileTarget("file:///tmp/a%20b.txt", &pbuf).?);
    try std.testing.expectEqualStrings("/tmp/dir.d/x", fileTarget("file:///tmp/dir.d/x", &pbuf).?);
    try std.testing.expect(fileTarget("file:///home/u/x.desktop", &pbuf) == null);
    try std.testing.expect(fileTarget("file:///home/u/x.AppImage", &pbuf) == null);
    try std.testing.expect(fileTarget("file:///tmp/a%00b", &pbuf) == null);
    try std.testing.expect(fileTarget("https://x", &pbuf) == null);
}

test "www. URLs need a dotted host and open as http" {
    var vt = try Term.VtState.init(std.testing.allocator, 60, 3, 4, &.{});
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
    var vt = try Term.VtState.init(gpa, cols, rows, 32, ring.storage);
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
        while (k > 0) : (k -= 1) testFeed(&ring, &vt, pieces[rand.uintLessThan(usize, pieces.len)]);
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
        const k_shift: usize = @min(@abs(scroll), rows);
        var dirty: [rows]bool = undefined;
        var wrap_changed: [rows]bool = undefined;
        for (0..rows) |r| {
            const from = Snap.src(r, scroll);
            const cells_from = if (from) |f| snap.row(f) else if (k_shift >= rows) snap.row(r) else snap.row(r);
            const old_wrap = if (from) |f| snap.wraps[f] else false;
            dirty[r] = !std.mem.eql(u64, @ptrCast(vt.rowCells(@intCast(r))), cells_from);
            wrap_changed[r] = vt.gridConst().viewRowWrapped(@intCast(r)) != old_wrap;
        }
        for (0..rows) |r| {
            if (!wrap_changed[r]) continue;
            dirty[r] = true;
            if (r + 1 < rows) dirty[r + 1] = true;
        }
        var got: Set = .{};
        update(&vt, &prev, scroll, &dirty, &got);
        var want: Set = .{};
        scan(&vt, &want);
        try std.testing.expectEqualSlices(Span, want.slice(), got.slice());
        prev = got;
        snap.take(&vt);
    }
}
