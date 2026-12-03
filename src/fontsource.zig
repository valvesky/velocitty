//! Platform font discovery and owned file bytes; no hardcoded primary font.
const std = @import("std");
const builtin = @import("builtin");

/// A selected face and its owned bytes: allocator memory, or a mapping when
/// `mapped` (free either with `deinit`). Native loaders return one sfnt;
/// Fontconfig may select a member of a shared TrueType/OpenType collection.
pub const Loaded = struct {
    bytes: []u8,
    index: u32 = 0,
    mapped: bool = false,

    pub fn deinit(self: Loaded, gpa: std.mem.Allocator) void {
        release(gpa, self.bytes, self.mapped);
    }
};

pub fn release(gpa: std.mem.Allocator, bytes: []u8, mapped: bool) void {
    if (!mapped) return gpa.free(bytes);
    if (builtin.os.tag != .linux) return;
    for (file_backed[0..file_backed_count], 0..) |region, i| {
        if (region.ptr != bytes.ptr) continue;
        file_backed_count -= 1;
        file_backed[i] = file_backed[file_backed_count];
        break;
    }
    _ = std.os.linux.munmap(bytes.ptr, bytes.len);
}

var file_backed: [16][]u8 = undefined;
var file_backed_count: usize = 0;

pub fn settle() void {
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

pub const Match = struct { path: []const u8, index: u32 };
pub const Resolved = struct { path: []u8, index: u32 };

pub const fallback_families: []const []const u8 = switch (builtin.os.tag) {
    .windows => &.{ "Segoe UI Emoji", "Segoe UI Symbol", "Microsoft YaHei", "Malgun Gothic" },
    .macos, .ios, .tvos, .watchos, .visionos => &.{ "Apple Color Emoji", "Apple Symbols", "PingFang SC" },
    else => &.{ "Noto Color Emoji", "DejaVu Sans Mono", "Noto Sans Symbols", "Noto Sans Symbols 2", "Noto Sans CJK JP" },
};

pub fn isEmojiFamily(name: []const u8) bool {
    return std.mem.eql(u8, name, "Noto Color Emoji") or std.mem.eql(u8, name, "Apple Color Emoji") or std.mem.eql(u8, name, "Segoe UI Emoji");
}

pub fn matchPath(output: []const u8, required_family: ?[]const u8) ?[]const u8 {
    var lines = std.mem.splitScalar(u8, output, '\n');
    const path = std.mem.trim(u8, lines.next() orelse return null, " \t\r");
    if (path.len == 0 or path[0] != '/') return null;
    if (required_family) |family| {
        const matched = lines.next() orelse return null;
        var names = std.mem.splitScalar(u8, matched, ',');
        while (names.next()) |name| {
            if (std.ascii.eqlIgnoreCase(std.mem.trim(u8, name, " \t\r"), family)) return path;
        }
        return null;
    }
    return path;
}

pub fn matchFace(output: []const u8, required_family: ?[]const u8) ?Match {
    const path = matchPath(output, required_family) orelse return null;
    var lines = std.mem.splitScalar(u8, output, '\n');
    _ = lines.next();
    _ = lines.next() orelse return null;
    const index = std.fmt.parseUnsigned(u32, std.mem.trim(u8, lines.next() orelse return null, " \t\r"), 10) catch return null;
    // Fontconfig packs a variable-font named instance in the upper 16 bits;
    // stb renders the default variation, but still needs the selected member.
    return .{ .path = path, .index = index & 0xffff };
}

const fc_format = "%{file}\n%{family}\n%{index}\n";

fn fcMatch(io: std.Io, gpa: std.mem.Allocator, family: []const u8, exact: bool, ran: *bool) ?Resolved {
    ran.* = false;
    const result = std.process.run(gpa, io, .{
        .argv = &.{ "fc-match", "-f", fc_format, family },
        .stdout_limit = .limited(4096),
        .stderr_limit = .limited(4096),
    }) catch return null;
    defer gpa.free(result.stdout);
    defer gpa.free(result.stderr);
    switch (result.term) {
        .exited => |code| if (code != 0) return null,
        else => return null,
    }
    ran.* = true;
    const face = matchFace(result.stdout, if (exact) family else null) orelse return null;
    return .{ .path = gpa.dupe(u8, face.path) catch return null, .index = face.index };
}

pub fn resolveFamily(io: std.Io, gpa: std.mem.Allocator, family: []const u8, exact: bool) ?Resolved {
    if (cache.lookup(io, family, exact)) |hit| {
        const face = hit orelse return null;
        return .{ .path = gpa.dupe(u8, face.path) catch return null, .index = face.index };
    }
    var ran = false;
    const face = fcMatch(io, gpa, family, exact, &ran);
    if (ran and (exact or face != null)) cache.store(io, family, exact, if (face) |f| .{ .path = f.path, .index = f.index } else null);
    return face;
}

pub const cache = struct {
    const linux = std.os.linux;
    const env = @import("env.zig");

    const Entry = struct {
        pattern: [256]u8 = undefined,
        pattern_len: usize = 0,
        path: [1024]u8 = undefined,
        path_len: usize = 0,
        index: u32 = 0,
        exact: bool = false,
        check: enum { none, wanted, running, done } = .none,
        tries: u8 = 0,

        fn name(self: *const Entry) []const u8 {
            return self.pattern[0..self.pattern_len];
        }

        fn face(self: *const Entry) ?Match {
            if (self.path_len == 0) return null;
            return .{ .path = self.path[0..self.path_len], .index = self.index };
        }

        fn set(self: *Entry, found: ?Match) bool {
            const match = found orelse {
                self.path_len = 0;
                self.index = 0;
                return true;
            };
            if (match.path.len > self.path.len) return false;
            for (match.path) |c| if (c < 0x20) return false;
            @memcpy(self.path[0..match.path.len], match.path);
            self.path_len = match.path.len;
            self.index = match.index;
            return true;
        }
    };

    const Check = struct {
        pattern: [256]u8 = undefined,
        pattern_len: usize,
        exact: bool,
        pid: linux.pid_t,
        fd: linux.fd_t,
        out: [4096]u8 = undefined,
        len: usize = 0,
    };

    var enabled = false;
    var root: ?[]const u8 = null;
    var stamp: u64 = 0;
    var entries: [32]Entry = undefined;
    var count: usize = 0;
    var wanted: usize = 0;
    var check: ?Check = null;

    pub fn load(io: std.Io) void {
        if (builtin.os.tag != .linux) return;
        refresh(io);
        var dir_buf: [std.fs.max_path_bytes]u8 = undefined;
        var path_buf: [std.fs.max_path_bytes]u8 = undefined;
        const dir = cacheDir(&dir_buf) orelse return;
        const path = std.fmt.bufPrint(&path_buf, "{s}/fonts", .{dir}) catch return;
        var text: [48 * 1024]u8 = undefined;
        const data = std.Io.Dir.cwd().readFile(io, path, &text) catch return;
        count = parse(data, stamp, &entries);
    }

    pub fn refresh(io: std.Io) void {
        if (builtin.os.tag != .linux) return;
        enabled = true;
        stamp = fontconfigStamp(io);
        count = 0;
        wanted = 0;
    }

    pub fn poll(io: std.Io) bool {
        if (builtin.os.tag != .linux or !enabled) return false;
        if (check == null) {
            if (wanted != 0) start();
            return false;
        }
        const run = &check.?;
        if (run.fd >= 0) {
            while (run.len < run.out.len) {
                const n = linux.read(run.fd, run.out[run.len..].ptr, run.out.len - run.len);
                switch (linux.errno(n)) {
                    .SUCCESS => {},
                    .INTR => continue,
                    .AGAIN => return false,
                    else => break,
                }
                if (n == 0) break;
                run.len += n;
            }
            _ = linux.close(run.fd);
            run.fd = -1;
        }
        var status: i32 = 0;
        const reaped = linux.waitpid(run.pid, &status, linux.W.NOHANG);
        const code: u32 = @bitCast(status);
        const ok = switch (linux.errno(reaped)) {
            .SUCCESS => if (reaped == 0) return false else linux.W.IFEXITED(code) and linux.W.EXITSTATUS(code) == 0,
            .INTR => return false,
            else => true,
        };
        const done = run.*;
        check = null;
        const at = find(done.pattern[0..done.pattern_len], done.exact) orelse return false;
        const entry = &entries[at];
        if (entry.check != .running) return false;
        const found = matchFace(done.out[0..done.len], if (entry.exact) entry.name() else null);
        if (!ok or done.len == 0 or (found == null and !entry.exact)) {
            retry(entry);
            return false;
        }
        entry.check = .done;
        if (sameFace(entry.face(), found)) return false;
        if (!entry.set(found)) remove(at);
        save(io);
        return true;
    }

    fn lookup(io: std.Io, pattern: []const u8, exact: bool) ??Match {
        if (builtin.os.tag != .linux or !enabled) return null;
        const at = find(pattern, exact) orelse return null;
        const entry = &entries[at];
        if (entry.face()) |face| {
            const st = std.Io.Dir.cwd().statFile(io, face.path, .{}) catch {
                remove(at);
                return null;
            };
            if (st.kind != .file) {
                remove(at);
                return null;
            }
        }
        if (entry.check == .none) {
            entry.check = .wanted;
            wanted += 1;
        }
        return @as(?Match, entry.face());
    }

    fn store(io: std.Io, pattern: []const u8, exact: bool, found: ?Match) void {
        if (builtin.os.tag != .linux or !enabled) return;
        const at = find(pattern, exact) orelse blk: {
            if (count == entries.len or pattern.len == 0 or pattern.len >= entries[0].pattern.len) return;
            for (pattern) |c| if (c < 0x20) return;
            entries[count] = .{ .pattern_len = pattern.len, .exact = exact };
            @memcpy(entries[count].pattern[0..pattern.len], pattern);
            count += 1;
            break :blk count - 1;
        };
        if (entries[at].check == .wanted) wanted -= 1;
        entries[at].check = .done;
        if (!entries[at].set(found)) remove(at);
        save(io);
    }

    fn find(pattern: []const u8, exact: bool) ?usize {
        for (entries[0..count], 0..) |*entry, i| {
            if (entry.exact == exact and std.mem.eql(u8, entry.name(), pattern)) return i;
        }
        return null;
    }

    fn remove(at: usize) void {
        if (entries[at].check == .wanted) wanted -= 1;
        count -= 1;
        entries[at] = entries[count];
    }

    fn sameFace(a: ?Match, b: ?Match) bool {
        const x = a orelse return b == null;
        const y = b orelse return false;
        return x.index == y.index and std.mem.eql(u8, x.path, y.path);
    }

    fn start() void {
        const at = for (entries[0..count], 0..) |*entry, i| {
            if (entry.check == .wanted) break i;
        } else {
            wanted = 0;
            return;
        };
        const entry = &entries[at];
        entry.check = .none;
        wanted -= 1;
        var pattern: [257]u8 = undefined;
        @memcpy(pattern[0..entry.pattern_len], entry.name());
        pattern[entry.pattern_len] = 0;
        var fds: [2]linux.fd_t = undefined;
        if (linux.errno(linux.pipe2(&fds, .{ .CLOEXEC = true, .NONBLOCK = true })) != .SUCCESS) return retry(entry);
        const pid = linux.fork();
        if (linux.errno(pid) != .SUCCESS) {
            _ = linux.close(fds[0]);
            _ = linux.close(fds[1]);
            return retry(entry);
        }
        if (pid == 0) {
            _ = linux.dup2(fds[1], 1);
            const sink = linux.open("/dev/null", .{ .ACCMODE = .WRONLY }, 0);
            if (linux.errno(sink) == .SUCCESS) _ = linux.dup2(@intCast(sink), 2);
            const argv = [_:null]?[*:0]const u8{ "fc-match", "-f", fc_format, @ptrCast(&pattern) };
            _ = execvp("fc-match", &argv);
            linux.exit(127);
        }
        _ = linux.close(fds[1]);
        entry.check = .running;
        check = .{ .pattern_len = entry.pattern_len, .exact = entry.exact, .pid = @intCast(pid), .fd = fds[0] };
        @memcpy(check.?.pattern[0..entry.pattern_len], entry.name());
    }

    fn retry(entry: *Entry) void {
        entry.check = .none;
        if (entry.tries == 3) return;
        entry.tries += 1;
        entry.check = .wanted;
        wanted += 1;
    }

    fn save(io: std.Io) void {
        var dir_buf: [std.fs.max_path_bytes]u8 = undefined;
        const dir = cacheDir(&dir_buf) orelse return;
        var text: [48 * 1024]u8 = undefined;
        const data = format(&text, stamp, entries[0..count]) orelse return;
        var tmp_buf: [std.fs.max_path_bytes]u8 = undefined;
        var path_buf: [std.fs.max_path_bytes]u8 = undefined;
        const tmp = std.fmt.bufPrint(&tmp_buf, "{s}/fonts.{d}", .{ dir, linux.getpid() }) catch return;
        const path = std.fmt.bufPrint(&path_buf, "{s}/fonts", .{dir}) catch return;
        const cwd = std.Io.Dir.cwd();
        cwd.createDirPath(io, dir) catch return;
        cwd.writeFile(io, .{ .sub_path = tmp, .data = data }) catch return;
        cwd.rename(tmp, cwd, path, io) catch cwd.deleteFile(io, tmp) catch {};
    }

    fn format(text: []u8, at: u64, list: []const Entry) ?[]const u8 {
        var len = (std.fmt.bufPrint(text, "velocitty-fonts 1 {x}\n", .{at}) catch return null).len;
        for (list) |*entry| {
            const face = entry.face();
            len += (std.fmt.bufPrint(text[len..], "{d}\t{d}\t{s}\t{s}\n", .{
                @intFromBool(entry.exact), entry.index, entry.name(), if (face) |f| f.path else "",
            }) catch return null).len;
        }
        return text[0..len];
    }

    fn parse(data: []const u8, at: u64, out: []Entry) usize {
        var lines = std.mem.splitScalar(u8, data, '\n');
        var header = std.mem.splitScalar(u8, lines.next() orelse return 0, ' ');
        if (!std.mem.eql(u8, header.next() orelse return 0, "velocitty-fonts")) return 0;
        if (!std.mem.eql(u8, header.next() orelse return 0, "1")) return 0;
        if ((std.fmt.parseUnsigned(u64, header.next() orelse return 0, 16) catch return 0) != at) return 0;
        var n: usize = 0;
        while (lines.next()) |line| {
            if (n == out.len) break;
            var fields = std.mem.splitScalar(u8, line, '\t');
            const exact = fields.next() orelse continue;
            const index = std.fmt.parseUnsigned(u32, fields.next() orelse continue, 10) catch continue;
            const pattern = fields.next() orelse continue;
            const path = fields.next() orelse continue;
            var entry: Entry = .{ .index = index, .exact = std.mem.eql(u8, exact, "1") };
            if (pattern.len == 0 or pattern.len >= entry.pattern.len or path.len > entry.path.len) continue;
            if (if (path.len == 0) !entry.exact else path[0] != '/') continue;
            @memcpy(entry.pattern[0..pattern.len], pattern);
            entry.pattern_len = pattern.len;
            @memcpy(entry.path[0..path.len], path);
            entry.path_len = path.len;
            out[n] = entry;
            n += 1;
        }
        return n;
    }

    fn cacheDir(buf: []u8) ?[]const u8 {
        return root orelse userPath(buf, "XDG_CACHE_HOME", ".cache", "velocitty");
    }

    fn userPath(buf: []u8, xdg: [:0]const u8, home_rel: []const u8, rel: []const u8) ?[]u8 {
        if (env.get(xdg)) |base| return std.fmt.bufPrint(buf, "{s}/{s}", .{ base, rel }) catch null;
        const home = env.get("HOME") orelse return null;
        return std.fmt.bufPrint(buf, "{s}/{s}/{s}", .{ home, home_rel, rel }) catch null;
    }

    fn fontconfigStamp(io: std.Io) u64 {
        var hash = std.hash.Wyhash.init(0);
        for ([_][:0]const u8{ "FONTCONFIG_FILE", "FONTCONFIG_PATH", "LC_ALL", "LC_CTYPE", "LANG" }) |key| {
            hash.update(env.get(key) orelse "");
            hash.update("\n");
        }
        var buf: [std.fs.max_path_bytes]u8 = undefined;
        mixStat(io, &hash, env.get("FONTCONFIG_FILE"));
        mixStat(io, &hash, userPath(&buf, "XDG_CONFIG_HOME", ".config", "fontconfig/fonts.conf"));
        mixStat(io, &hash, userPath(&buf, "XDG_CONFIG_HOME", ".config", "fontconfig/conf.d"));
        mixStat(io, &hash, userPath(&buf, "XDG_CACHE_HOME", ".cache", "fontconfig"));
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
};

extern "c" fn execvp(file: [*:0]const u8, argv: [*:null]const ?[*:0]const u8) c_int;

pub fn resolveFamilyFile(io: std.Io, gpa: std.mem.Allocator, family: []const u8, exact: bool) ?[]u8 {
    return (resolveFamily(io, gpa, family, exact) orelse return null).path;
}

pub fn loadFile(io: std.Io, gpa: std.mem.Allocator, path: []const u8) ![]u8 {
    const file = try std.Io.Dir.cwd().openFile(io, path, .{});
    defer file.close(io);
    const len = try file.length(io);
    if (len > 64 * 1024 * 1024) return error.FileTooLarge;
    const bytes = try gpa.alloc(u8, @intCast(len));
    errdefer gpa.free(bytes);
    if (try file.readPositionalAll(io, bytes, 0) != bytes.len) return error.InvalidFont;
    return bytes;
}

fn mapFile(io: std.Io, path: []const u8) ![]u8 {
    const linux = std.os.linux;
    const file = try std.Io.Dir.cwd().openFile(io, path, .{});
    defer file.close(io);
    const len = try file.length(io);
    if (len == 0) return error.InvalidFont;
    if (len > 64 * 1024 * 1024) return error.FileTooLarge;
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

pub extern fn velocitty_font_load(family: [*:0]const u8, bold: c_int, italic: c_int, exact: c_int, len: *usize, index: *c_uint) ?[*]u8;
pub extern fn velocitty_ttc_member(ttc: [*]const u8, ttc_len: usize, dir: [*]const u8, dir_len: usize, index: *c_uint) c_int;
pub extern fn velocitty_font_free(data: [*]u8) void;

pub fn loadFamily(gpa: std.mem.Allocator, io: std.Io, family: []const u8, bold: bool, italic: bool, exact: bool) anyerror!Loaded {
    if (builtin.os.tag == .linux) {
        var buf: [256]u8 = undefined;
        const pattern = try std.fmt.bufPrint(&buf, "{s}{s}{s}", .{
            family, if (bold) ":weight=bold" else "", if (italic) ":slant=italic" else "",
        });
        const face = resolveFamily(io, gpa, pattern, exact) orelse return error.InvalidFont;
        defer gpa.free(face.path);
        return .{ .bytes = try mapFile(io, face.path), .index = face.index, .mapped = true };
    }
    var name: [256]u8 = undefined;
    if (family.len >= name.len or std.mem.indexOfScalar(u8, family, 0) != null) return error.InvalidFont;
    @memcpy(name[0..family.len], family);
    name[family.len] = 0;
    var n: usize = 0;
    var index: c_uint = 0;
    const data = velocitty_font_load(@ptrCast(&name), @intFromBool(bold), @intFromBool(italic), @intFromBool(exact), &n, &index) orelse return error.InvalidFont;
    defer velocitty_font_free(data);
    return .{ .bytes = try gpa.dupe(u8, data[0..n]), .index = index };
}

test "fontconfig matches retain collection members and family validation" {
    const output = "/fonts/cjk.ttc\nNoto Sans CJK SC,Noto Sans CJK SC Regular\n2\n";
    const face = matchFace(output, "Noto Sans CJK SC").?;
    try std.testing.expectEqualStrings("/fonts/cjk.ttc", face.path);
    try std.testing.expectEqual(@as(u32, 2), face.index);
    try std.testing.expect(matchFace(output, "Noto Sans CJK JP") == null);
    try std.testing.expectEqual(@as(u32, 2), matchFace("/fonts/cjk.ttc\nSubstitute\n65538\n", null).?.index);
    try std.testing.expect(matchFace("/fonts/cjk.ttc\nFamily\ninvalid\n", null) == null);
    try std.testing.expect(matchFace("/fonts/cjk.ttc\nFamily\n", null) == null);
}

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
    var entries: [3]cache.Entry = undefined;
    for (&entries, [_][]const u8{ "monospace", "monospace:weight=bold", "Missing Family" }) |*entry, pattern| {
        entry.* = .{ .pattern_len = pattern.len };
        @memcpy(entry.pattern[0..pattern.len], pattern);
    }
    try std.testing.expect(entries[0].set(.{ .path = "/fonts/Regular.ttf", .index = 0 }));
    try std.testing.expect(entries[1].set(.{ .path = "/fonts/Collection.ttc", .index = 3 }));
    entries[2].exact = true;
    try std.testing.expect(entries[2].set(null));
    try std.testing.expect(!entries[0].set(.{ .path = "/fonts/a\tb.ttf", .index = 0 }));
    const long: [1025]u8 = @splat('/');
    try std.testing.expect(!entries[0].set(.{ .path = &long, .index = 0 }));
    var text: [4096]u8 = undefined;
    const data = cache.format(&text, 0xabc, &entries).?;
    var loaded: [4]cache.Entry = undefined;
    try std.testing.expectEqual(@as(usize, 0), cache.parse(data, 0xabd, &loaded));
    try std.testing.expectEqual(@as(usize, 3), cache.parse(data, 0xabc, &loaded));
    try std.testing.expectEqualStrings("monospace:weight=bold", loaded[1].name());
    try std.testing.expect(cache.sameFace(entries[1].face(), loaded[1].face()));
    try std.testing.expectEqual(@as(u32, 3), loaded[1].face().?.index);
    try std.testing.expect(loaded[2].exact and loaded[2].face() == null);
    const bad = "velocitty-fonts 1 abc\n0\t0\tmonospace\trelative.ttf\n0\t0\tmonospace\t\n1\tx\tA\t/a.ttf\n1\t2\tB\t/b.ttc\n";
    try std.testing.expectEqual(@as(usize, 1), cache.parse(bad, 0xabc, &loaded));
    try std.testing.expectEqualStrings("B", loaded[0].name());
    try std.testing.expectEqual(@as(usize, 0), cache.parse("velocitty-fonts 2 abc\n1\t2\tB\t/b.ttc\n", 0xabc, &loaded));
}

test "a stale cached font is served once, then replaced by fontconfig's answer" {
    if (builtin.os.tag != .linux) return error.SkipZigTest;
    const linux = std.os.linux;
    const gpa = std.testing.allocator;
    var threaded = std.Io.Threaded.init(gpa, .{ .environ = std.testing.environ });
    defer threaded.deinit();
    const io = threaded.io();
    const real = resolveFamily(io, gpa, "monospace", false) orelse return error.SkipZigTest;
    defer gpa.free(real.path);
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    var root_buf: [128]u8 = undefined;
    cache.root = try std.fmt.bufPrint(&root_buf, ".zig-cache/tmp/{s}", .{tmp.sub_path});
    cache.enabled = true;
    cache.stamp = 7;
    defer {
        cache.enabled = false;
        cache.root = null;
        cache.count = 0;
        cache.wanted = 0;
    }
    cache.store(io, "monospace", false, .{ .path = "/proc/self/exe", .index = 9 });
    cache.store(io, "Velocitty Missing Test Font", true, null);
    cache.count = 0;
    cache.enabled = false;
    cache.stamp = 0;
    var text: [4096]u8 = undefined;
    var path_buf: [160]u8 = undefined;
    const path = try std.fmt.bufPrint(&path_buf, "{s}/fonts", .{cache.root.?});
    cache.count = cache.parse(try std.Io.Dir.cwd().readFile(io, path, &text), 7, &cache.entries);
    cache.enabled = true;
    cache.stamp = 7;
    try std.testing.expectEqual(@as(usize, 2), cache.count);
    try std.testing.expect(resolveFamily(io, gpa, "Velocitty Missing Test Font", true) == null);
    const stale = resolveFamily(io, gpa, "monospace", false).?;
    defer gpa.free(stale.path);
    try std.testing.expectEqualStrings("/proc/self/exe", stale.path);
    try std.testing.expectEqual(@as(usize, 2), cache.wanted);
    var changed: usize = 0;
    var turns: usize = 0;
    while (cache.wanted != 0 or cache.check != null) : (turns += 1) {
        try std.testing.expect(turns < 4096);
        if (cache.poll(io)) changed += 1;
        if (cache.check) |run| {
            var pfd = [1]linux.pollfd{.{ .fd = run.fd, .events = linux.POLL.IN }};
            _ = linux.poll(&pfd, 1, if (run.fd < 0) 1 else 5000);
        }
    }
    try std.testing.expectEqual(@as(usize, 1), changed);
    const fresh = resolveFamily(io, gpa, "monospace", false).?;
    defer gpa.free(fresh.path);
    try std.testing.expectEqualStrings(real.path, fresh.path);
    try std.testing.expectEqual(real.index, fresh.index);
    try std.testing.expectEqual(@as(usize, 0), cache.wanted);
    var saved: [2]cache.Entry = undefined;
    try std.testing.expectEqual(@as(usize, 2), cache.parse(try std.Io.Dir.cwd().readFile(io, path, &text), 7, &saved));
    try std.testing.expectEqualStrings(real.path, saved[0].face().?.path);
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
    release(std.testing.allocator, other, true);
    try std.testing.expectEqual(pending, file_backed_count);
    release(std.testing.allocator, bytes, true);
}
