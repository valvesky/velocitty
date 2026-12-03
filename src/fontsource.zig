//! The font set a terminal draws with: binding the configured families to
//! a `Type.Context`, remembering fontconfig's answers across runs, and
//! keeping mapped font files valid.
const std = @import("std");
const builtin = @import("builtin");
const Type = @import("type.zig");
const FontFile = @import("fontfile.zig");
const env = @import("env.zig");
const TestFonts = @import("testfonts.zig");

/// The family used when none is configured: fontconfig's alias on Linux,
/// the system's monospace font elsewhere.
pub const default_family = "monospace";

/// A built-in fallback family; `emoji_only` ones are tried only for emoji.
pub const Fallback = struct { name: []const u8, emoji_only: bool = false };

/// Tried after the configured fallbacks, in order.
pub const fallbacks: []const Fallback = switch (builtin.os.tag) {
    .windows => &.{ .{ .name = "Segoe UI Emoji", .emoji_only = true }, .{ .name = "Segoe UI Symbol" }, .{ .name = "Microsoft YaHei" }, .{ .name = "Malgun Gothic" } },
    .macos, .ios, .tvos, .watchos, .visionos => &.{ .{ .name = "Apple Color Emoji", .emoji_only = true }, .{ .name = "Apple Symbols" }, .{ .name = "PingFang SC" } },
    else => &.{ .{ .name = "Noto Color Emoji", .emoji_only = true }, .{ .name = "DejaVu Sans Mono" }, .{ .name = "Noto Sans Symbols" }, .{ .name = "Noto Sans Symbols 2" }, .{ .name = "Noto Sans CJK JP" } },
};

/// The fonts a terminal draws with.
pub const Request = struct {
    /// Null: `default_family`.
    family: ?[]const u8 = null,
    /// Load the primary face from this file instead (and no style faces).
    file: ?[]const u8 = null,
    /// Configured fallback families, tried before the built-in `fallbacks`.
    fallbacks: []const []const u8 = &.{},
    /// Look this set's faces up through fontconfig answers remembered
    /// across runs (Linux; one store per process): the first such bind
    /// starts from the remembered ones, later ones afresh. `tick` then
    /// re-checks them and watches fontconfig's configuration.
    cache: bool = false,
};

/// Replace `ctx`'s fonts with the requested set: the primary face now; its
/// bold, italic and bold-italic faces, the configured fallbacks and the
/// built-in ones when a style or a missing glyph first needs them. `io`
/// must outlive the binding.
pub fn bind(ctx: *Type.Context, io: std.Io, request: Request) !void {
    const loader: Type.FontLoader = if (builtin.os.tag == .linux and request.cache) remembered: {
        const stamp = fontconfigStamp(io);
        if (cache) |*c| c.reset(stamp) else {
            cache = .{ .stamp = stamp };
            cache.?.load(io);
        }
        break :remembered loadRemembered;
    } else loadFamily;
    const gpa = ctx.allocator;
    ctx.clearFonts();
    const family = request.family orelse default_family;
    const primary: Type.Loaded = if (request.file) |path| .{ .bytes = try FontFile.read(io, gpa, path) } else try loader(gpa, io, family, .{}, false);
    _ = try ctx.addOwnedFont(primary, .{});
    if (request.file == null) {
        for ([_]Type.Style{ .{ .bold = true }, .{ .italic = true }, .{ .bold = true, .italic = true } }) |style| {
            try ctx.addLazyFont(io, family, .{ .style = style }, false, loader);
        }
    }
    for (request.fallbacks) |name| try ctx.addLazyFont(io, name, .{}, true, loader);
    for (fallbacks) |fallback| try ctx.addLazyFont(io, fallback.name, .{ .emoji_only = fallback.emoji_only }, true, loader);
}

var last_settle: i128 = 0;
var last_watch: i128 = 0;

/// Background work for the bound fonts, once per main-loop turn: copy a
/// mapped font file into memory (when `idle`, else at most once a second),
/// re-check remembered fontconfig answers and watch fontconfig's
/// configuration. True when the fonts should be bound again.
pub fn tick(io: std.Io, idle: bool) bool {
    const now: i128 = @intCast(std.Io.Timestamp.now(io, .awake).nanoseconds);
    if (idle or now -| last_settle >= std.time.ns_per_s) {
        settle();
        last_settle = now;
    }
    if (builtin.os.tag != .linux) return false;
    const c = if (cache) |*c| c else return false;
    if (c.poll(io)) return true;
    if (now -| last_watch < 250 * std.time.ns_per_ms) return false;
    last_watch = now;
    return fontconfigStamp(io) != c.stamp;
}

/// `Type.Loaded.free` for `mapFile` bytes.
fn unmap(_: std.mem.Allocator, bytes: []u8) void {
    if (builtin.os.tag != .linux) return;
    for (file_backed[0..file_backed_count], 0..) |region, i| {
        if (region.ptr != bytes.ptr) continue;
        file_backed_count -= 1;
        file_backed[i] = file_backed[file_backed_count];
        break;
    }
    _ = std.os.linux.munmap(bytes.ptr, bytes.len);
}

/// Mapped font files still backed by their file, which a package upgrade
/// may truncate under us; `settle` copies them into memory one at a time.
var file_backed: [16][]u8 = undefined;
var file_backed_count: usize = 0;

fn settle() void {
    if (builtin.os.tag != .linux or file_backed_count == 0) return;
    const linux = std.os.linux;
    const bytes = file_backed[file_backed_count - 1];
    const addr = linux.mmap(null, bytes.len, .{ .READ = true, .WRITE = true }, .{ .TYPE = .PRIVATE, .ANONYMOUS = true }, -1, 0);
    if (linux.errno(addr) != .SUCCESS) return;
    file_backed_count -= 1;
    const copy: [*]u8 = @ptrFromInt(addr);
    @memcpy(copy[0..bytes.len], bytes);
    _ = linux.mprotect(copy, bytes.len, .{ .READ = true });
    const moved = linux.mremap(copy, bytes.len, bytes.len, .{ .MAYMOVE = true, .FIXED = true }, bytes.ptr);
    if (linux.errno(moved) == .SUCCESS) return;
    const again = linux.mmap(bytes.ptr, bytes.len, .{ .READ = true, .WRITE = true }, .{ .TYPE = .PRIVATE, .ANONYMOUS = true, .FIXED = true }, -1, 0);
    if (linux.errno(again) == .SUCCESS) {
        @memcpy(bytes, copy[0..bytes.len]);
        _ = linux.mprotect(bytes.ptr, bytes.len, .{ .READ = true });
    }
    _ = linux.munmap(copy, bytes.len);
}

fn fileStyle(style: Type.Style) FontFile.Style {
    return .{ .bold = style.bold, .italic = style.italic };
}

/// The installed face of `family` in `style` (with `exact`, that family's,
/// not a substitute), through the `remembered` answers when given; free
/// its path with `gpa`.
fn resolve(io: std.Io, gpa: std.mem.Allocator, remembered: ?*Cache, family: []const u8, style: Type.Style, exact: bool) ?FontFile.Face {
    var buf: [FontFile.max_pattern]u8 = undefined;
    const pattern = FontFile.pattern(&buf, family, fileStyle(style)) catch return null;
    const required = if (exact) family else null;
    const c = remembered orelse return FontFile.match(gpa, pattern, required, .process) catch null;
    const key = Cache.Key.init(family, style, exact);
    if (key) |*k| if (c.lookup(io, k)) |hit| {
        const face = hit orelse return null;
        return .{ .path = gpa.dupe(u8, face.path) catch return null, .index = face.index };
    };
    const face = FontFile.match(gpa, pattern, required, .process) catch return null;
    if (key) |*k| if (exact or face != null) c.store(io, k, face);
    return face;
}

/// The remembered fontconfig answers, once a `bind` asks for them.
var cache: ?Cache = null;

/// Fontconfig's answers for one fontconfig configuration (`stamp`), kept in
/// a file across runs. Each is re-checked once, in the background, after
/// it is first used.
const Cache = struct {
    /// Where the file is kept (null: the user's cache directory).
    dir: ?[]const u8 = null,
    stamp: u64,
    entries: [32]Entry = undefined,
    count: usize = 0,
    wanted: usize = 0,
    check: ?Check = null,

    /// What a lookup asks for.
    const Key = struct {
        family_buf: [256]u8 = undefined,
        family_len: usize = 0,
        style: Type.Style = .{},
        /// Only `family` will do, not a substitute.
        exact: bool = false,

        /// Null when the family cannot be kept in the file.
        fn init(family_name: []const u8, style: Type.Style, exact: bool) ?Key {
            var key: Key = .{ .style = style, .exact = exact };
            if (family_name.len == 0 or family_name.len > key.family_buf.len) return null;
            for (family_name) |ch| if (ch < 0x20) return null;
            @memcpy(key.family_buf[0..family_name.len], family_name);
            key.family_len = family_name.len;
            return key;
        }

        fn family(self: *const Key) []const u8 {
            return self.family_buf[0..self.family_len];
        }

        fn eql(a: *const Key, b: *const Key) bool {
            return a.exact == b.exact and a.style == b.style and std.mem.eql(u8, a.family(), b.family());
        }
    };

    const Entry = struct {
        key: Key,
        path: [1024]u8 = undefined,
        path_len: usize = 0,
        index: u32 = 0,
        check: enum { none, wanted, running, done } = .none,
        tries: u8 = 0,

        fn face(self: *const Entry) ?FontFile.Face {
            if (self.path_len == 0) return null;
            return .{ .path = self.path[0..self.path_len], .index = self.index };
        }

        fn set(self: *Entry, found: ?FontFile.Face) bool {
            const match = found orelse {
                self.path_len = 0;
                self.index = 0;
                return true;
            };
            if (match.path.len > self.path.len) return false;
            for (match.path) |ch| if (ch < 0x20) return false;
            @memcpy(self.path[0..match.path.len], match.path);
            self.path_len = match.path.len;
            self.index = match.index;
            return true;
        }
    };

    const Check = struct { key: Key, query: FontFile.Query };

    /// Read the answers saved for `stamp`.
    fn load(self: *Cache, io: std.Io) void {
        var dir_buf: [std.fs.max_path_bytes]u8 = undefined;
        var path_buf: [std.fs.max_path_bytes]u8 = undefined;
        const dir = self.cacheDir(&dir_buf) orelse return;
        const path = std.fmt.bufPrint(&path_buf, "{s}/fonts", .{dir}) catch return;
        var text: [48 * 1024]u8 = undefined;
        const data = std.Io.Dir.cwd().readFile(io, path, &text) catch return;
        self.count = parse(data, self.stamp, &self.entries);
    }

    /// Forget every answer, for fontconfig configuration `stamp`.
    fn reset(self: *Cache, stamp: u64) void {
        self.stamp = stamp;
        self.count = 0;
        self.wanted = 0;
    }

    /// Advance the background check; true when it changed an answer.
    fn poll(self: *Cache, io: std.Io) bool {
        const run = if (self.check) |*run| run else {
            if (self.wanted != 0) self.start();
            return false;
        };
        const answer = run.query.poll(false) orelse return false;
        defer self.check = null;
        const at = self.find(&run.key) orelse return false;
        const entry = &self.entries[at];
        if (entry.check != .running) return false;
        const output = answer orelse "";
        const found = FontFile.parse(output, if (entry.key.exact) entry.key.family() else null);
        if (output.len == 0 or (found == null and !entry.key.exact)) {
            self.retry(entry);
            return false;
        }
        entry.check = .done;
        if (sameFace(entry.face(), found)) return false;
        if (!entry.set(found)) self.remove(at);
        self.save(io);
        return true;
    }

    fn lookup(self: *Cache, io: std.Io, key: *const Key) ??FontFile.Face {
        const at = self.find(key) orelse return null;
        const entry = &self.entries[at];
        if (entry.face()) |face| {
            const st = std.Io.Dir.cwd().statFile(io, face.path, .{}) catch {
                self.remove(at);
                return null;
            };
            if (st.kind != .file) {
                self.remove(at);
                return null;
            }
        }
        if (entry.check == .none) {
            entry.check = .wanted;
            self.wanted += 1;
        }
        return @as(?FontFile.Face, entry.face());
    }

    fn store(self: *Cache, io: std.Io, key: *const Key, found: ?FontFile.Face) void {
        const at = self.find(key) orelse blk: {
            if (self.count == self.entries.len) return;
            self.entries[self.count] = .{ .key = key.* };
            self.count += 1;
            break :blk self.count - 1;
        };
        if (self.entries[at].check == .wanted) self.wanted -= 1;
        self.entries[at].check = .done;
        if (!self.entries[at].set(found)) self.remove(at);
        self.save(io);
    }

    fn find(self: *Cache, key: *const Key) ?usize {
        for (self.entries[0..self.count], 0..) |*entry, i| {
            if (entry.key.eql(key)) return i;
        }
        return null;
    }

    fn remove(self: *Cache, at: usize) void {
        if (self.entries[at].check == .wanted) self.wanted -= 1;
        self.count -= 1;
        self.entries[at] = self.entries[self.count];
    }

    fn sameFace(a: ?FontFile.Face, b: ?FontFile.Face) bool {
        const x = a orelse return b == null;
        const y = b orelse return false;
        return x.index == y.index and std.mem.eql(u8, x.path, y.path);
    }

    /// Start fc-match for the first wanted entry.
    fn start(self: *Cache) void {
        const at = for (self.entries[0..self.count], 0..) |*entry, i| {
            if (entry.check == .wanted) break i;
        } else {
            self.wanted = 0;
            return;
        };
        const entry = &self.entries[at];
        entry.check = .none;
        self.wanted -= 1;
        var buf: [FontFile.max_pattern]u8 = undefined;
        const pattern = FontFile.pattern(&buf, entry.key.family(), fileStyle(entry.key.style)) catch return self.retry(entry);
        const query = FontFile.Query.start(pattern, .process) orelse return self.retry(entry);
        entry.check = .running;
        self.check = .{ .key = entry.key, .query = query };
    }

    fn retry(self: *Cache, entry: *Entry) void {
        entry.check = .none;
        if (entry.tries == 3) return;
        entry.tries += 1;
        entry.check = .wanted;
        self.wanted += 1;
    }

    fn save(self: *Cache, io: std.Io) void {
        var dir_buf: [std.fs.max_path_bytes]u8 = undefined;
        const dir = self.cacheDir(&dir_buf) orelse return;
        var text: [48 * 1024]u8 = undefined;
        const data = format(&text, self.stamp, self.entries[0..self.count]) orelse return;
        var tmp_buf: [std.fs.max_path_bytes]u8 = undefined;
        var path_buf: [std.fs.max_path_bytes]u8 = undefined;
        const tmp = std.fmt.bufPrint(&tmp_buf, "{s}/fonts.{d}", .{ dir, std.os.linux.getpid() }) catch return;
        const path = std.fmt.bufPrint(&path_buf, "{s}/fonts", .{dir}) catch return;
        const cwd = std.Io.Dir.cwd();
        cwd.createDirPath(io, dir) catch return;
        cwd.writeFile(io, .{ .sub_path = tmp, .data = data }) catch return;
        cwd.rename(tmp, cwd, path, io) catch cwd.deleteFile(io, tmp) catch {};
    }

    /// One line per entry: exact, style (bit 0 italic, bit 1 bold), face
    /// index, family, path (empty: no such family).
    fn format(text: []u8, at: u64, list: []const Entry) ?[]const u8 {
        var len = (std.fmt.bufPrint(text, "velocitty-fonts 2 {x}\n", .{at}) catch return null).len;
        for (list) |*entry| {
            const face = entry.face();
            len += (std.fmt.bufPrint(text[len..], "{d}\t{d}\t{d}\t{s}\t{s}\n", .{
                @intFromBool(entry.key.exact), @as(u2, @bitCast(entry.key.style)), entry.index, entry.key.family(), if (face) |f| f.path else "",
            }) catch return null).len;
        }
        return text[0..len];
    }

    fn parse(data: []const u8, at: u64, out: []Entry) usize {
        var lines = std.mem.splitScalar(u8, data, '\n');
        var header = std.mem.splitScalar(u8, lines.next() orelse return 0, ' ');
        if (!std.mem.eql(u8, header.next() orelse return 0, "velocitty-fonts")) return 0;
        if (!std.mem.eql(u8, header.next() orelse return 0, "2")) return 0;
        if ((std.fmt.parseUnsigned(u64, header.next() orelse return 0, 16) catch return 0) != at) return 0;
        var n: usize = 0;
        while (lines.next()) |line| {
            if (n == out.len) break;
            var fields = std.mem.splitScalar(u8, line, '\t');
            const exact = std.mem.eql(u8, fields.next() orelse continue, "1");
            const style: Type.Style = @bitCast(std.fmt.parseUnsigned(u2, fields.next() orelse continue, 10) catch continue);
            const index = std.fmt.parseUnsigned(u32, fields.next() orelse continue, 10) catch continue;
            const key = Key.init(fields.next() orelse continue, style, exact) orelse continue;
            const path = fields.next() orelse continue;
            var entry: Entry = .{ .key = key, .index = index };
            if (path.len > entry.path.len) continue;
            if (if (path.len == 0) !exact else path[0] != '/') continue;
            @memcpy(entry.path[0..path.len], path);
            entry.path_len = path.len;
            out[n] = entry;
            n += 1;
        }
        return n;
    }

    fn cacheDir(self: *const Cache, buf: []u8) ?[]const u8 {
        return self.dir orelse env.userPath(buf, "XDG_CACHE_HOME", ".cache", "velocitty");
    }
};

/// Fingerprint of what fontconfig's answers depend on: its environment,
/// configuration files and caches.
fn fontconfigStamp(io: std.Io) u64 {
    var hash = std.hash.Wyhash.init(0);
    for ([_][:0]const u8{ "FONTCONFIG_FILE", "FONTCONFIG_PATH", "LC_ALL", "LC_CTYPE", "LANG" }) |key| {
        hash.update(env.get(key) orelse "");
        hash.update("\n");
    }
    var buf: [std.fs.max_path_bytes]u8 = undefined;
    mixStat(io, &hash, env.get("FONTCONFIG_FILE"));
    mixStat(io, &hash, env.userPath(&buf, "XDG_CONFIG_HOME", ".config", "fontconfig/fonts.conf"));
    mixStat(io, &hash, env.userPath(&buf, "XDG_CONFIG_HOME", ".config", "fontconfig/conf.d"));
    mixStat(io, &hash, env.userPath(&buf, "XDG_CACHE_HOME", ".cache", "fontconfig"));
    for ([_][]const u8{ "/etc/fonts/fonts.conf", "/etc/fonts/local.conf", "/etc/fonts/conf.d", "/var/cache/fontconfig" }) |path| {
        mixStat(io, &hash, path);
    }
    return hash.final();
}

fn mixStat(io: std.Io, hash: *std.hash.Wyhash, path: ?[]const u8) void {
    const st = std.Io.Dir.cwd().statFile(io, path orelse return hash.update("?"), .{}) catch return hash.update("-");
    hash.update(std.mem.asBytes(&st.inode));
    hash.update(std.mem.asBytes(&st.size));
    hash.update(std.mem.asBytes(&st.mtime.nanoseconds));
}

fn mapFile(io: std.Io, path: []const u8) ![]u8 {
    const linux = std.os.linux;
    const file = try std.Io.Dir.cwd().openFile(io, path, .{});
    defer file.close(io);
    const len = try file.length(io);
    if (len == 0) return error.InvalidFont;
    if (len > FontFile.max_bytes) return error.FileTooLarge;
    const addr = linux.mmap(null, @intCast(len), .{ .READ = true }, .{ .TYPE = .PRIVATE }, file.handle, 0);
    if (linux.errno(addr) != .SUCCESS) return error.InvalidFont;
    const bytes = @as([*]u8, @ptrFromInt(addr))[0..@intCast(len)];
    if (file_backed_count == file_backed.len) settle();
    if (file_backed_count < file_backed.len) {
        file_backed[file_backed_count] = bytes;
        file_backed_count += 1;
    }
    return bytes;
}

/// `Type.FontLoader` for installed families. `error.FontNotFound` when no
/// such family is installed (with `exact`), or none at all.
fn loadFamily(gpa: std.mem.Allocator, io: std.Io, family: []const u8, style: Type.Style, exact: bool) anyerror!Type.Loaded {
    return load(gpa, io, null, family, style, exact);
}

/// `loadFamily` through the remembered fontconfig answers.
fn loadRemembered(gpa: std.mem.Allocator, io: std.Io, family: []const u8, style: Type.Style, exact: bool) anyerror!Type.Loaded {
    return load(gpa, io, if (cache) |*c| c else null, family, style, exact);
}

fn load(gpa: std.mem.Allocator, io: std.Io, remembered: ?*Cache, family: []const u8, style: Type.Style, exact: bool) !Type.Loaded {
    if (builtin.os.tag == .linux) {
        const face = resolve(io, gpa, remembered, family, style, exact) orelse return error.FontNotFound;
        defer gpa.free(face.path);
        return .{ .bytes = try mapFile(io, face.path), .index = face.index, .free = unmap };
    }
    const system = !exact and std.mem.eql(u8, family, default_family);
    const font = try FontFile.native(gpa, if (system) null else family, fileStyle(style), exact);
    return .{ .bytes = font.bytes, .index = font.index };
}

extern fn velocitty_ttc_member(ttc: [*]const u8, ttc_len: usize, dir: [*]const u8, dir_len: usize, index: *c_uint) c_int;

test "ttc member selection matches the sfnt directory" {
    const ttc = &@import("type/truetype.zig").testing.collection;
    var idx: c_uint = 99;
    // Member 1 directory: 12-byte header + 7 entries at offset 144.
    try std.testing.expectEqual(@as(c_int, 1), velocitty_ttc_member(ttc, ttc.len, ttc[144..].ptr, 124, &idx));
    try std.testing.expectEqual(@as(c_uint, 1), idx);
    try std.testing.expectEqual(@as(c_int, 1), velocitty_ttc_member(ttc, ttc.len, ttc[20..].ptr, 124, &idx));
    try std.testing.expectEqual(@as(c_uint, 0), idx);
    var bad: [124]u8 = undefined;
    @memcpy(&bad, ttc[144..268]);
    bad[40] ^= 1;
    try std.testing.expectEqual(@as(c_int, 0), velocitty_ttc_member(ttc, ttc.len, &bad, bad.len, &idx));
    // Directory running past the end of the collection never matches.
    try std.testing.expectEqual(@as(c_int, 0), velocitty_ttc_member(ttc, ttc.len, ttc[144..].ptr, 124 + 4096, &idx));
    // Not a collection.
    try std.testing.expectEqual(@as(c_int, 0), velocitty_ttc_member(ttc[20..].ptr, 508, ttc[20..].ptr, 124, &idx));
}

test "font cache file keeps matches and misses for one fontconfig state" {
    var entries: [3]Cache.Entry = .{
        .{ .key = Cache.Key.init("monospace", .{}, false).? },
        .{ .key = Cache.Key.init("monospace", .{ .bold = true }, false).? },
        // A family with fontconfig syntax in it is kept as it is.
        .{ .key = Cache.Key.init("Missing: Family", .{ .italic = true }, true).? },
    };
    try std.testing.expect(Cache.Key.init("a\tb", .{}, false) == null);
    try std.testing.expect(entries[0].set(.{ .path = "/fonts/Regular.ttf", .index = 0 }));
    try std.testing.expect(entries[1].set(.{ .path = "/fonts/Collection.ttc", .index = 3 }));
    try std.testing.expect(entries[2].set(null));
    try std.testing.expect(!entries[0].set(.{ .path = "/fonts/a\tb.ttf", .index = 0 }));
    const long: [1025]u8 = @splat('/');
    try std.testing.expect(!entries[0].set(.{ .path = &long, .index = 0 }));
    var text: [4096]u8 = undefined;
    const data = Cache.format(&text, 0xabc, &entries).?;
    var loaded: [4]Cache.Entry = undefined;
    try std.testing.expectEqual(@as(usize, 0), Cache.parse(data, 0xabd, &loaded));
    try std.testing.expectEqual(@as(usize, 3), Cache.parse(data, 0xabc, &loaded));
    for (&entries, loaded[0..3]) |*want, *got| try std.testing.expect(want.key.eql(&got.key));
    try std.testing.expect(Cache.sameFace(entries[1].face(), loaded[1].face()));
    try std.testing.expectEqual(@as(u32, 3), loaded[1].face().?.index);
    try std.testing.expectEqualStrings("Missing: Family", loaded[2].key.family());
    try std.testing.expect(loaded[2].key.exact and loaded[2].face() == null);
    const bad = "velocitty-fonts 2 abc\n0\t0\t0\tmonospace\trelative.ttf\n0\t0\t0\tmonospace\t\n1\t0\tx\tA\t/a.ttf\n1\t4\t0\tA\t/a.ttf\n1\t2\t2\tB\t/b.ttc\n";
    try std.testing.expectEqual(@as(usize, 1), Cache.parse(bad, 0xabc, &loaded));
    try std.testing.expectEqualStrings("B", loaded[0].key.family());
    try std.testing.expect(loaded[0].key.style.bold and !loaded[0].key.style.italic);
    try std.testing.expectEqual(@as(usize, 0), Cache.parse("velocitty-fonts 1 abc\n1\t2\tB\t/b.ttc\n", 0xabc, &loaded));
}

test "a stale cached font is served once, then replaced by fontconfig's answer" {
    if (builtin.os.tag != .linux) return error.SkipZigTest;
    const linux = std.os.linux;
    const gpa = std.testing.allocator;
    var threaded = std.Io.Threaded.init(gpa, .{ .environ = std.testing.environ });
    defer threaded.deinit();
    const io = threaded.io();
    const real = resolve(io, gpa, null, "monospace", .{}, false) orelse return error.SkipZigTest;
    defer gpa.free(real.path);
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    var dir_buf: [128]u8 = undefined;
    const dir = try std.fmt.bufPrint(&dir_buf, ".zig-cache/tmp/{s}", .{tmp.sub_path});
    var earlier: Cache = .{ .dir = dir, .stamp = 7 };
    earlier.store(io, &Cache.Key.init("monospace", .{}, false).?, .{ .path = "/proc/self/exe", .index = 9 });
    earlier.store(io, &Cache.Key.init("Velocitty Missing Test Font", .{}, true).?, null);
    var changed_config: Cache = .{ .dir = dir, .stamp = 8 };
    changed_config.load(io);
    try std.testing.expectEqual(@as(usize, 0), changed_config.count);

    var c: Cache = .{ .dir = dir, .stamp = 7 };
    c.load(io);
    try std.testing.expectEqual(@as(usize, 2), c.count);
    try std.testing.expect(resolve(io, gpa, &c, "Velocitty Missing Test Font", .{}, true) == null);
    const stale = resolve(io, gpa, &c, "monospace", .{}, false).?;
    defer gpa.free(stale.path);
    try std.testing.expectEqualStrings("/proc/self/exe", stale.path);
    try std.testing.expectEqual(@as(usize, 2), c.wanted);
    var changed: usize = 0;
    var turns: usize = 0;
    while (c.wanted != 0 or c.check != null) : (turns += 1) {
        try std.testing.expect(turns < 4096);
        if (c.poll(io)) changed += 1;
        if (c.check) |run| {
            var pfd = [1]linux.pollfd{.{ .fd = run.query.fd, .events = linux.POLL.IN }};
            _ = linux.poll(&pfd, 1, if (run.query.fd < 0) 1 else 5000);
        }
    }
    try std.testing.expectEqual(@as(usize, 1), changed);
    const fresh = resolve(io, gpa, &c, "monospace", .{}, false).?;
    defer gpa.free(fresh.path);
    try std.testing.expectEqualStrings(real.path, fresh.path);
    try std.testing.expectEqual(real.index, fresh.index);
    try std.testing.expectEqual(@as(usize, 0), c.wanted);
    var saved: Cache = .{ .dir = dir, .stamp = 7 };
    saved.load(io);
    try std.testing.expectEqual(@as(usize, 2), saved.count);
    try std.testing.expectEqualStrings(real.path, saved.entries[0].face().?.path);
}

test "a mapped font survives truncation of its file once settled" {
    if (builtin.os.tag != .linux) return error.SkipZigTest;
    const io = std.testing.io;
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    var data: [3 * 4096 + 17]u8 = undefined;
    for (&data, 0..) |*byte, i| byte.* = @truncate(i *% 31);
    try tmp.dir.writeFile(io, .{ .sub_path = "font.bin", .data = &data });
    var path_buf: [128]u8 = undefined;
    const path = try std.fmt.bufPrint(&path_buf, ".zig-cache/tmp/{s}/font.bin", .{tmp.sub_path});
    const pending = file_backed_count;
    const bytes = try mapFile(io, path);
    try std.testing.expectEqual(pending + 1, file_backed_count);
    settle();
    try std.testing.expectEqual(pending, file_backed_count);
    try tmp.dir.writeFile(io, .{ .sub_path = "font.bin", .data = "" });
    try std.testing.expectEqualSlices(u8, &data, bytes);
    try tmp.dir.writeFile(io, .{ .sub_path = "font.bin", .data = &data });
    const other = try mapFile(io, path);
    try std.testing.expectEqual(pending + 1, file_backed_count);
    unmap(std.testing.allocator, other);
    try std.testing.expectEqual(pending, file_backed_count);
    unmap(std.testing.allocator, bytes);
}

test "fontconfig collection loads the selected outline face" {
    if (@import("builtin").os.tag != .linux) return error.SkipZigTest;
    const a = std.testing.allocator;
    var threaded = std.Io.Threaded.init(a, .{ .environ = std.testing.environ });
    defer threaded.deinit();
    const loaded = loadFamily(a, threaded.io(), "Noto Sans CJK SC", .{}, true) catch |err| switch (err) {
        error.FontNotFound => return error.SkipZigTest,
        else => return err,
    };
    defer loaded.deinit(a);
    if (loaded.index == 0) return error.SkipZigTest;
    const first = try @import("type/truetype.zig").Font.open(loaded.bytes);
    const selected = try @import("type/truetype.zig").Font.openIndex(loaded.bytes, loaded.index);
    try std.testing.expect(selected.outline);
    // This character has locale-specific glyph forms in Noto's CJK collection.
    try std.testing.expect((try first.glyphIndex(0x9AA8)) != (try selected.glyphIndex(0x9AA8)));
}

test "an exact lookup accepts its family in every style" {
    if (builtin.os.tag != .linux) return error.SkipZigTest;
    const gpa = std.testing.allocator;
    const family = "DejaVu Sans Mono";
    const regular = try TestFonts.load(family, .{});
    defer regular.deinit(gpa);
    const io = std.testing.io;
    // The user's fontconfig may alias the family to another one.
    const found = loadFamily(gpa, io, family, .{}, true) catch |err| switch (err) {
        error.FontNotFound => return error.SkipZigTest,
        else => return err,
    };
    defer found.deinit(gpa);
    var checked = false;
    for ([_]Type.Style{ .{ .bold = true }, .{ .italic = true }, .{ .bold = true, .italic = true } }) |style| {
        // Fontconfig answers a missing style with the regular file.
        const want = try TestFonts.load(family, fileStyle(style));
        defer want.deinit(gpa);
        if (std.mem.eql(u8, want.bytes, regular.bytes)) continue;
        const styled = try loadFamily(gpa, io, family, style, true);
        defer styled.deinit(gpa);
        try std.testing.expect(!std.mem.eql(u8, styled.bytes, found.bytes));
        checked = true;
    }
    if (!checked) return error.SkipZigTest;
}

test "a bind without the cache neither reads nor writes it" {
    if (builtin.os.tag != .linux) return error.SkipZigTest;
    const gpa = std.testing.allocator;
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    var dir_buf: [128]u8 = undefined;
    const dir = try std.fmt.bufPrint(&dir_buf, ".zig-cache/tmp/{s}", .{tmp.sub_path});
    // An earlier bind asked for it.
    cache = .{ .dir = dir, .stamp = 1 };
    defer cache = null;
    const io = std.testing.io;
    var ctx = try Type.Context.init(gpa, .{});
    defer ctx.deinit();
    bind(&ctx, io, .{}) catch return error.SkipZigTest;
    _ = try ctx.glyphStyled('A', 16, .{ .bold = true });
    try std.testing.expectEqual(@as(usize, 0), cache.?.count);
}
test "native fonts load real primary faces and reject unrelated substitutions" {
    if (builtin.os.tag == .linux) return error.SkipZigTest;
    var ctx = try Type.Context.init(std.testing.allocator, .{});
    defer ctx.deinit();
    try bind(&ctx, std.Io.Threaded.global_single_threaded.io(), .{});
    const glyph = try ctx.glyph('A', 16);
    try std.testing.expect(glyph.advance > 0);
    try std.testing.expectError(error.FontNotFound, FontFile.native(std.testing.allocator, "VelocittyMissingFont123", .{}, true));
}

test "macOS emoji fallback loads on demand and rasterizes color pixels" {
    if (builtin.os.tag != .macos) return error.SkipZigTest;
    const gpa = std.testing.allocator;
    var ctx = try Type.Context.init(gpa, .{});
    defer ctx.deinit();
    try bind(&ctx, std.Io.Threaded.global_single_threaded.io(), .{});
    _ = try ctx.glyph('A', 16);
    try std.testing.expectEqual(@as(usize, 1), ctx.faces.items.len);

    const glyph = try ctx.glyph(0x1F638, 32);
    try std.testing.expect(glyph.color and glyph.glyph_id != 0);
    try std.testing.expect(glyph.width > 0 and glyph.height > 0);
    var colored: usize = 0;
    for (0..glyph.height) |y| {
        for (0..glyph.width) |x| {
            const offset = (@as(usize, glyph.atlas_y) + y) * ctx.color_atlas.width + glyph.atlas_x + x;
            const pixel = ctx.color_atlas.pixels[offset];
            const r = (pixel >> 16) & 0xff;
            const g = (pixel >> 8) & 0xff;
            const b = pixel & 0xff;
            if (pixel >> 24 >= 32 and (r != g or r != b)) colored += 1;
        }
    }
    try std.testing.expect(colored > 8);
    const loaded_faces = ctx.faces.items.len;
    const cached = try ctx.glyph(0x1F638, 32);
    try std.testing.expectEqual(glyph.font_id, cached.font_id);
    try std.testing.expectEqual(loaded_faces, ctx.faces.items.len);
}

test "configured fonts defer coverage and styles while preserving fallback order" {
    if (builtin.os.tag != .linux) return error.SkipZigTest;
    const gpa = std.testing.allocator;
    var threaded = std.Io.Threaded.init(gpa, .{ .environ = std.testing.environ });
    defer threaded.deinit();
    const io = threaded.io();
    for ([_][]const u8{ "Noto Sans Symbols", "Noto Sans Symbols 2" }) |name| {
        const face = resolve(io, gpa, null, name, .{}, true) orelse return error.SkipZigTest;
        gpa.free(face.path);
    }
    const primary = try loadFamily(gpa, io, default_family, .{}, false);
    defer primary.deinit(gpa);
    const fallback_lists = [_][]const []const u8{
        &.{ "Noto Sans Symbols 2", "Velocitty Missing Test Font", "Noto Sans Symbols", "Noto Sans Symbols 2" },
        &.{ "Noto Sans Symbols", "Noto Sans Symbols 2", "Noto Sans Symbols" },
    };
    for (fallback_lists, 0..) |list, round| {
        var ctx = try Type.Context.init(gpa, .{});
        defer ctx.deinit();
        try bind(&ctx, io, .{ .fallbacks = list });
        try std.testing.expectEqual(@as(usize, 1), ctx.faces.items.len);
        try std.testing.expectEqualSlices(u8, primary.bytes, ctx.faces.items[0].font.bytes);
        var duplicate_count: usize = 0;
        for (ctx.lazy_fonts.items) |lazy| {
            if (std.mem.eql(u8, lazy.name, "Noto Sans Symbols 2")) duplicate_count += 1;
        }
        try std.testing.expectEqual(@as(usize, 1), duplicate_count);
        const first_custom = if (round == 0) "Noto Sans Symbols 2" else "Noto Sans Symbols";
        const first_fallback = for (ctx.lazy_fonts.items) |lazy| {
            if (!lazy.options.style.bold and !lazy.options.style.italic) break lazy;
        } else unreachable;
        try std.testing.expectEqualStrings(first_custom, first_fallback.name);
        const ascii = try ctx.glyph('A', 16);
        try std.testing.expectEqual(ctx.primary.?, ascii.font_id);
        try std.testing.expectEqual(@as(usize, 1), ctx.faces.items.len);
        _ = try ctx.glyph(0x10FFFF, 16);
        for (ctx.lazy_fonts.items) |candidate| {
            if (std.mem.eql(u8, candidate.name, "Velocitty Missing Test Font")) {
                try std.testing.expect(candidate.attempted);
                try std.testing.expect(candidate.id == null);
            }
        }
        for ([_]u21{ 0x25B0, 0x25B1, 0x280B }) |cp| {
            const glyph = try ctx.glyph(cp, 16);
            try std.testing.expect(glyph.glyph_id != 0);
        }
    }
}
