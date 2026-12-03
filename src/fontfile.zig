//! Installed font files: which file (and collection member) the system
//! picks for a family, and its bytes. Fontconfig's `fc-match` on Linux,
//! the native font API (platform/font.c) elsewhere.
const std = @import("std");
const builtin = @import("builtin");
const Spawn = @import("spawn.zig");
const linux = std.os.linux;

/// Largest font file loaded. Apple Color Emoji carries several sbix
/// strikes and exceeds 64 MiB.
pub const max_bytes = if (builtin.os.tag.isDarwin()) 512 << 20 else 64 << 20;

pub const Style = struct { bold: bool = false, italic: bool = false };

/// A font file's bytes, owned by the allocator given to `deinit`, and the
/// face selected in them (a collection member, else zero).
pub const Font = struct {
    bytes: []u8,
    index: u32 = 0,

    pub fn deinit(self: Font, gpa: std.mem.Allocator) void {
        gpa.free(self.bytes);
    }
};

pub fn read(io: std.Io, gpa: std.mem.Allocator, path: []const u8) ![]u8 {
    const file = try std.Io.Dir.cwd().openFile(io, path, .{});
    defer file.close(io);
    const len = try file.length(io);
    if (len > max_bytes) return error.FileTooLarge;
    const bytes = try gpa.alloc(u8, @intCast(len));
    errdefer gpa.free(bytes);
    if (try file.readPositionalAll(io, bytes, 0) != bytes.len) return error.InvalidFont;
    return bytes;
}

/// A font file and the face in it (a collection member, else zero).
pub const Face = struct { path: []const u8, index: u32 };

/// Longest fontconfig `pattern`.
pub const max_pattern = 512;

/// The fontconfig pattern for `family` in `style`, in `buf`. The family is
/// escaped: fontconfig reads `\`, `-`, `,` and `:` in it as syntax.
pub fn pattern(buf: *[max_pattern]u8, family: []const u8, style: Style) error{NoSpaceLeft}![]const u8 {
    var n: usize = 0;
    for (family) |ch| {
        if (std.mem.indexOfScalar(u8, "\\-,:", ch) != null) {
            if (n == buf.len) return error.NoSpaceLeft;
            buf[n] = '\\';
            n += 1;
        }
        if (n == buf.len) return error.NoSpaceLeft;
        buf[n] = ch;
        n += 1;
    }
    const tail = try std.fmt.bufPrint(buf[n..], "{s}{s}", .{
        if (style.bold) ":weight=bold" else "", if (style.italic) ":slant=italic" else "",
    });
    return buf[0 .. n + tail.len];
}

const fc_format = "%{file}\n%{family}\n%{index}\n";

/// The face in `fc-match` output; with `family`, only when fontconfig
/// matched that family rather than a substitute.
pub fn parse(output: []const u8, family: ?[]const u8) ?Face {
    var lines = std.mem.splitScalar(u8, output, '\n');
    const path = std.mem.trim(u8, lines.next() orelse return null, " \t\r");
    if (path.len == 0 or path[0] != '/') return null;
    const families = lines.next() orelse return null;
    if (family) |want| {
        var names = std.mem.splitScalar(u8, families, ',');
        while (names.next()) |name| {
            if (std.ascii.eqlIgnoreCase(std.mem.trim(u8, name, " \t\r"), want)) break;
        } else return null;
    }
    const index = std.fmt.parseUnsigned(u32, std.mem.trim(u8, lines.next() orelse return null, " \t\r"), 10) catch return null;
    // Fontconfig packs a variable-font named instance in the upper 16 bits;
    // stb renders the default variation, but still needs the selected member.
    return .{ .path = path, .index = index & 0xffff };
}

/// The environment `fc-match` runs in: this process's, or none (fontconfig
/// then reads only the system configuration).
pub const Environ = enum { process, none };

/// A running `fc-match`, its answer read from a pipe.
pub const Query = struct {
    pid: linux.pid_t,
    fd: linux.fd_t,
    out: [4096]u8 = undefined,
    len: usize = 0,

    pub fn start(pat: []const u8, environ: Environ) ?Query {
        var z: [max_pattern + 1]u8 = undefined;
        if (pat.len >= z.len or std.mem.indexOfScalar(u8, pat, 0) != null) return null;
        @memcpy(z[0..pat.len], pat);
        z[pat.len] = 0;
        const argv = [_:null]?[*:0]const u8{ "fc-match", "-f", fc_format, @ptrCast(&z) };
        const empty = [_:null]?[*:0]const u8{};
        var path_buf: [4096]u8 = undefined;
        const file = Spawn.findOnPath("fc-match", &path_buf) orelse return null;
        var fds: [2]linux.fd_t = undefined;
        if (linux.errno(linux.pipe2(&fds, .{ .CLOEXEC = true, .NONBLOCK = true })) != .SUCCESS) return null;
        const pid = linux.fork();
        if (linux.errno(pid) != .SUCCESS) {
            _ = linux.close(fds[0]);
            _ = linux.close(fds[1]);
            return null;
        }
        if (pid == 0) Spawn.exec(file, &argv, fds[1], switch (environ) {
            .process => null,
            .none => &empty,
        });
        _ = linux.close(fds[1]);
        return .{ .pid = @intCast(pid), .fd = fds[0] };
    }

    /// Read what fc-match wrote and reap it, waiting for that with `wait`.
    /// Null while it runs; then its output, or null when it failed.
    pub fn poll(self: *Query, wait: bool) ??[]const u8 {
        while (self.fd >= 0 and self.len < self.out.len) {
            const n = linux.read(self.fd, self.out[self.len..].ptr, self.out.len - self.len);
            switch (linux.errno(n)) {
                .SUCCESS => {
                    if (n == 0) break;
                    self.len += n;
                },
                .INTR => {},
                .AGAIN => {
                    if (!wait) return null;
                    var pfd = [1]linux.pollfd{.{ .fd = self.fd, .events = linux.POLL.IN }};
                    _ = linux.poll(&pfd, 1, -1);
                },
                else => break,
            }
        }
        if (self.fd >= 0) {
            _ = linux.close(self.fd);
            self.fd = -1;
        }
        while (true) {
            var status: i32 = 0;
            const reaped = linux.waitpid(self.pid, &status, if (wait) 0 else linux.W.NOHANG);
            const ok = switch (linux.errno(reaped)) {
                .SUCCESS => if (reaped == 0) return null else exited: {
                    const code: u32 = @bitCast(status);
                    break :exited linux.W.IFEXITED(code) and linux.W.EXITSTATUS(code) == 0;
                },
                .INTR => if (wait) continue else return null,
                // Reaped elsewhere: judge by the output.
                else => true,
            };
            return if (ok) @as(?[]const u8, self.out[0..self.len]) else @as(?[]const u8, null);
        }
    }
};

/// Fontconfig's face for `pat` (with `family`, only that family's): null
/// when there is none, `error.QueryFailed` when fc-match did not answer.
/// Free the path with `gpa`.
pub fn match(gpa: std.mem.Allocator, pat: []const u8, family: ?[]const u8, environ: Environ) !?Face {
    var query = Query.start(pat, environ) orelse return error.QueryFailed;
    const output = query.poll(true).? orelse return error.QueryFailed;
    const face = parse(output, family) orelse return null;
    return .{ .path = try gpa.dupe(u8, face.path), .index = face.index };
}

/// Null `family`: the system's monospace font. Fonts over `limit` bytes are not loaded.
extern fn velocitty_font_load(family: ?[*:0]const u8, bold: c_int, italic: c_int, exact: c_int, limit: usize, len: *usize, index: *c_uint) ?[*]u8;
extern fn velocitty_font_free(data: [*]u8) void;

/// The native font API's face of `family` (null: the system's monospace
/// font) in `style`. `error.FontNotFound` when there is none or, with
/// `exact`, that family is not installed. Not on Linux.
pub fn native(gpa: std.mem.Allocator, family: ?[]const u8, style: Style, exact: bool) !Font {
    var name: [256]u8 = undefined;
    if (family) |f| {
        if (f.len >= name.len or std.mem.indexOfScalar(u8, f, 0) != null) return error.InvalidFont;
        @memcpy(name[0..f.len], f);
        name[f.len] = 0;
    }
    var n: usize = 0;
    var index: c_uint = 0;
    const data = velocitty_font_load(if (family == null) null else @ptrCast(&name), @intFromBool(style.bold), @intFromBool(style.italic), @intFromBool(exact), max_bytes, &n, &index) orelse return error.FontNotFound;
    defer velocitty_font_free(data);
    return .{ .bytes = try gpa.dupe(u8, data[0..n]), .index = index };
}

test "fontconfig matches retain collection members and family validation" {
    const output = "/fonts/cjk.ttc\nNoto Sans CJK SC,Noto Sans CJK SC Regular\n2\n";
    const face = parse(output, "Noto Sans CJK SC").?;
    try std.testing.expectEqualStrings("/fonts/cjk.ttc", face.path);
    try std.testing.expectEqual(@as(u32, 2), face.index);
    try std.testing.expect(parse(output, "Noto Sans CJK JP") == null);
    try std.testing.expectEqual(@as(u32, 2), parse("/fonts/cjk.ttc\nSubstitute\n65538\n", null).?.index);
    try std.testing.expect(parse("/fonts/cjk.ttc\nFamily\ninvalid\n", null) == null);
    try std.testing.expect(parse("/fonts/cjk.ttc\nFamily\n", null) == null);
}

test "fontconfig fallbacks require an installed family, not a substitute" {
    const output = "/fonts/Example.ttf\nExample Sans,Example Sans Regular\n0\n";
    try std.testing.expectEqualStrings("/fonts/Example.ttf", parse(output, "Example Sans").?.path);
    try std.testing.expectEqualStrings("/fonts/Example.ttf", parse(output, "example sans regular").?.path);
    try std.testing.expect(parse(output, "Missing Font") == null);
    try std.testing.expect(parse(output, "Example") == null);
    // Primary fontconfig patterns and generic aliases still allow substitution.
    try std.testing.expectEqualStrings("/fonts/Example.ttf", parse(output, null).?.path);
    try std.testing.expect(parse("", null) == null);
    try std.testing.expect(parse("relative.ttf\nExample Sans\n0\n", "Example Sans") == null);
    try std.testing.expect(parse("/fonts/Example.ttf\n", "Example Sans") == null);
}

test "a family's fontconfig syntax characters are escaped" {
    var buf: [max_pattern]u8 = undefined;
    try std.testing.expectEqualStrings("DejaVu Sans Mono", try pattern(&buf, "DejaVu Sans Mono", .{}));
    try std.testing.expectEqualStrings("Foo\\-12:weight=bold:slant=italic", try pattern(&buf, "Foo-12", .{ .bold = true, .italic = true }));
    try std.testing.expectEqualStrings("A\\,B\\:C\\\\D:slant=italic", try pattern(&buf, "A,B:C\\D", .{ .italic = true }));
    const long: [max_pattern / 2 + 1]u8 = @splat('-');
    try std.testing.expectError(error.NoSpaceLeft, pattern(&buf, &long, .{}));
}
