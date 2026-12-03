//! The desktop around the window on Linux: the display scale and refresh
//! rate (Hyprland, else the toolkit environment), notifications, opening
//! links, and the reload signal.
const std = @import("std");
const builtin = @import("builtin");
const env = @import("env.zig");
const Uri = @import("uri.zig");
const Spawn = @import("spawn.zig");

fn jsonFloatAfter(obj: []const u8, key: []const u8) ?f32 {
    const at = std.mem.indexOf(u8, obj, key) orelse return null;
    var p = at + key.len;
    while (p < obj.len and (obj[p] == ' ' or obj[p] == '\t')) p += 1;
    const start = p;
    if (p < obj.len and obj[p] == '-') p += 1;
    while (p < obj.len and (std.ascii.isDigit(obj[p]) or obj[p] == '.')) p += 1;
    if (p == start) return null;
    return std.fmt.parseFloat(f32, obj[start..p]) catch null;
}

fn parseFocusedFloat(json: []const u8, key: []const u8) ?f32 {
    var fallback: ?f32 = null;
    var i: usize = 0;
    while (i < json.len) {
        if (json[i] != '{') {
            i += 1;
            continue;
        }
        const start = i;
        var depth: u32 = 0;
        while (i < json.len) {
            if (json[i] == '{') depth += 1;
            if (json[i] == '}') {
                depth -= 1;
                if (depth == 0) {
                    i += 1;
                    break;
                }
            }
            i += 1;
        }
        const obj = json[start..i];
        const value = jsonFloatAfter(obj, key) orelse continue;
        fallback = value;
        if (std.mem.indexOf(u8, obj, "\"focused\":true") != null) return value;
        if (std.mem.indexOf(u8, obj, "\"focused\": true") != null) return value;
    }
    return fallback;
}

/// What the compositor reports for the focused monitor (Hyprland only).
const Monitor = struct {
    scale: ?f32 = null,
    hz: ?u32 = null,
};

fn hyprlandRequest(request: []const u8, reply: []u8) ?[]const u8 {
    if (builtin.os.tag != .linux) return null;
    const linux = std.os.linux;
    const runtime = env.get("XDG_RUNTIME_DIR") orelse return null;
    const instance = env.get("HYPRLAND_INSTANCE_SIGNATURE") orelse return null;
    var addr: linux.sockaddr.un = .{ .path = @splat(0) };
    _ = std.fmt.bufPrint(addr.path[0 .. addr.path.len - 1], "{s}/hypr/{s}/.socket.sock", .{ runtime, instance }) catch return null;
    const sock = linux.socket(linux.AF.UNIX, linux.SOCK.STREAM | linux.SOCK.CLOEXEC | linux.SOCK.NONBLOCK, 0);
    if (linux.errno(sock) != .SUCCESS) return null;
    const fd: linux.fd_t = @intCast(sock);
    defer _ = linux.close(fd);
    if (linux.errno(linux.connect(fd, &addr, @sizeOf(linux.sockaddr.un))) != .SUCCESS) return null;
    if (linux.write(fd, request.ptr, request.len) != request.len) return null;
    var len: usize = 0;
    while (len < reply.len) {
        var pfd = [1]linux.pollfd{.{ .fd = fd, .events = linux.POLL.IN }};
        const ready = linux.poll(&pfd, 1, 250);
        if (linux.errno(ready) == .INTR) continue;
        if (linux.errno(ready) != .SUCCESS or ready == 0) return null;
        const n = linux.read(fd, reply[len..].ptr, reply.len - len);
        if (linux.errno(n) == .INTR or linux.errno(n) == .AGAIN) continue;
        if (linux.errno(n) != .SUCCESS) return null;
        if (n == 0) return reply[0..len];
        len += n;
    }
    return null;
}

fn focusedMonitor() Monitor {
    var reply: [64 * 1024]u8 = undefined;
    const json = hyprlandRequest("j/monitors", &reply) orelse return .{};
    var mon: Monitor = .{};
    if (parseFocusedFloat(json, "\"scale\":")) |scale| {
        if (validScale(scale)) mon.scale = scale;
    }
    if (parseFocusedFloat(json, "\"refreshRate\":")) |hz| {
        if (hz >= 20 and hz <= 500) mon.hz = @max(1, @as(u32, @intFromFloat(@round(hz))));
    }
    return mon;
}

fn scaleVar(name: [:0]const u8) ?f32 {
    const p = env.get(name) orelse return null;
    const n = std.fmt.parseFloat(f32, p) catch return null;
    return if (validScale(n)) n else null;
}

/// A display scale worth believing.
pub fn validScale(scale: f32) bool {
    return std.math.isFinite(scale) and scale >= 0.25 and scale <= 8;
}

/// The toolkit scale the environment asks for (GDK, then Qt), else 1.
pub fn envScale() f32 {
    return scaleVar("GDK_SCALE") orelse scaleVar("QT_SCALE_FACTOR") orelse 1;
}

/// The focused display's scale and refresh rate on Linux, from the
/// compositor (the scale also from the environment), asked at most every
/// half second unless forced: the query is a socket round-trip.
pub const Display = struct {
    scale: f32 = 1,
    /// Frames per second; 60 until the compositor says otherwise.
    hz: u32 = 60,
    at_ms: i64 = 0,

    pub fn init(io: std.Io) Display {
        var d: Display = .{};
        d.read(io);
        return d;
    }

    pub fn refresh(self: *Display, io: std.Io, force: bool) void {
        if (!force and nowMs(io) -| self.at_ms < 500) return;
        self.read(io);
    }

    fn read(self: *Display, io: std.Io) void {
        const monitor = focusedMonitor();
        self.scale = monitor.scale orelse envScale();
        if (monitor.hz) |hz| self.hz = hz;
        self.at_ms = nowMs(io);
    }

    fn nowMs(io: std.Io) i64 {
        return @intCast(@divTrunc(std.Io.Timestamp.now(io, .awake).nanoseconds, 1_000_000));
    }
};

/// `notify-send` processes not yet reaped; while all are taken, further
/// notifications are dropped.
var notify_children: [64]i32 = @splat(0);

/// Collect finished notification processes; call once per main-loop turn
/// so none lingers as a zombie.
pub fn reapNotifications() void {
    if (builtin.os.tag != .linux) return;
    const linux = std.os.linux;
    for (&notify_children) |*pid| {
        if (pid.* == 0) continue;
        var status: i32 = 0;
        const rc = linux.waitpid(pid.*, &status, linux.W.NOHANG);
        const err = linux.errno(rc);
        if ((err == .SUCCESS and rc != 0) or err == .CHILD) pid.* = 0;
    }
}

/// Show a desktop notification (`notify-send`; Linux only).
pub fn notify(title: []const u8, body: []const u8) void {
    if (builtin.os.tag != .linux) return;
    reapNotifications();
    const slot = for (&notify_children) |*pid| {
        if (pid.* == 0) break pid;
    } else return;
    var title_buf: [128]u8 = undefined;
    var body_buf: [512]u8 = undefined;
    slot.* = spawn(&notifyArgv(title, body, &title_buf, &body_buf), false) orelse 0;
}

/// `notify-send`'s arguments: the title (default "Velocitty") cut to 127
/// bytes, the body to 511.
fn notifyArgv(title: []const u8, body: []const u8, title_buf: *[128]u8, body_buf: *[512]u8) [4:null]?[*:0]const u8 {
    return .{ "notify-send", "--", zcopy(title_buf, if (title.len == 0) "Velocitty" else title), zcopy(body_buf, body) };
}

/// Opening links needs `xdg-open`: Linux only. Elsewhere Ctrl+click
/// selects as usual and no hand pointer shows.
pub const can_open_links = builtin.os.tag == .linux;

/// Whether `openLink` would hand `uri` to the desktop.
pub fn canOpen(uri: []const u8) bool {
    var buf: [Uri.max_len]u8 = undefined;
    return openable(uri, &buf) != null;
}

/// Hand a link target to the desktop (`xdg-open`), if `openable` allows it.
pub fn openLink(uri: []const u8) void {
    var buf: [Uri.max_len]u8 = undefined;
    const target = openable(uri, &buf) orelse return;
    var arg: [Uri.max_len + 1]u8 = undefined;
    if (target.len >= arg.len) return;
    const argv = [_:null]?[*:0]const u8{ "xdg-open", zcopy(&arg, target) };
    _ = spawn(&argv, true);
}

/// What `uri` opens as, or null when it must not be opened: `openTarget`'s
/// rules, and a local file must exist and not be executable (a symlink is
/// judged by its target), since its handler may run it rather than show it.
fn openable(uri: []const u8, buf: []u8) ?[]const u8 {
    if (!can_open_links) return null;
    const linux = std.os.linux;
    var uts: linux.utsname = undefined;
    const host: []const u8 = if (linux.errno(linux.uname(&uts)) == .SUCCESS) std.mem.sliceTo(&uts.nodename, 0) else "";
    const target = openTarget(uri, host, buf) orelse return null;
    if (std.ascii.startsWithIgnoreCase(target, "file:")) {
        var pbuf: [Uri.max_len + 1]u8 = undefined;
        const path = fileTarget(target, &pbuf) orelse return null;
        var st: linux.Statx = undefined;
        const rc = linux.statx(linux.AT.FDCWD, path.ptr, 0, .{ .TYPE = true, .MODE = true }, &st);
        if (linux.errno(rc) != .SUCCESS) return null;
        if (!linux.S.ISDIR(st.mode) and st.mode & 0o111 != 0) return null;
    }
    return target;
}

/// Run `argv[0]` (found on PATH) with stdio on /dev/null and no other
/// inherited descriptors. With `detach`, in its own session and reparented
/// to init, so it neither holds the PTY nor needs reaping; else as our
/// child, whose pid is returned.
fn spawn(argv: [*:null]const ?[*:0]const u8, detach: bool) ?i32 {
    if (builtin.os.tag != .linux) return null;
    const linux = std.os.linux;
    var path_buf: [4096]u8 = undefined;
    const file = Spawn.findOnPath(std.mem.span(argv[0].?), &path_buf) orelse return null;
    const rc = linux.fork();
    if (linux.errno(rc) != .SUCCESS) return null;
    if (rc != 0) {
        if (!detach) return @intCast(rc);
        // The intermediate child exits at once after forking the real one.
        var status: i32 = 0;
        while (linux.errno(linux.waitpid(@intCast(rc), &status, 0)) == .INTR) {}
        return null;
    }
    if (detach) {
        _ = linux.setsid();
        const grandchild = linux.fork();
        if (linux.errno(grandchild) != .SUCCESS or grandchild != 0) linux.exit(0);
    }
    Spawn.exec(file, argv, null, null);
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
    for (uri) |b| if (!Uri.isByte(b)) return null;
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

/// Set by SIGUSR1/SIGUSR2 (`installReloadSignal`): reload config and fonts.
var reload_requested = std.atomic.Value(bool).init(false);

/// Whether a reload signal arrived since the last call.
pub fn takeReloadSignal() bool {
    return reload_requested.swap(false, .acq_rel);
}

pub fn installReloadSignal() void {
    switch (builtin.os.tag) {
        .linux, .macos => {
            const act: std.posix.Sigaction = .{
                .handler = .{ .handler = struct {
                    fn handle(_: std.posix.SIG) callconv(.c) void {
                        reload_requested.store(true, .release);
                    }
                }.handle },
                .mask = std.posix.sigemptyset(),
                .flags = std.posix.SA.RESTART,
            };
            std.posix.sigaction(.USR1, &act, null);
            std.posix.sigaction(.USR2, &act, null);
        },
        else => {},
    }
}

fn zcopy(buf: []u8, src: []const u8) [:0]u8 {
    const n = @min(src.len, buf.len - 1);
    @memcpy(buf[0..n], src[0..n]);
    buf[n] = 0;
    return buf[0..n :0];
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

test "notifications are cut to fit, not dropped" {
    var title_buf: [128]u8 = undefined;
    var body_buf: [512]u8 = undefined;
    const long: [16 * 1024]u8 = @splat('x');
    const argv = notifyArgv(&long, &long, &title_buf, &body_buf);
    try std.testing.expectEqual(@as(usize, 127), std.mem.len(argv[2].?));
    try std.testing.expectEqual(@as(usize, 511), std.mem.len(argv[3].?));
    const short = notifyArgv("", "done", &title_buf, &body_buf);
    try std.testing.expectEqualStrings("Velocitty", std.mem.span(short[2].?));
    try std.testing.expectEqualStrings("done", std.mem.span(short[3].?));
}

test "notification reaper collects exited tracked children" {
    if (builtin.os.tag != .linux) return error.SkipZigTest;
    const linux = std.os.linux;
    const rc = linux.fork();
    try std.testing.expectEqual(linux.E.SUCCESS, linux.errno(rc));
    if (rc == 0) linux.exit(0);
    const pid: linux.pid_t = @intCast(rc);
    var status: i32 = 0;
    defer _ = linux.waitpid(pid, &status, 0);
    var info: linux.siginfo_t = undefined;
    var waited: usize = undefined;
    while (true) {
        waited = linux.waitid(.PID, pid, &info, linux.W.EXITED | linux.W.NOWAIT, null);
        if (linux.errno(waited) != .INTR) break;
    }
    try std.testing.expectEqual(linux.E.SUCCESS, linux.errno(waited));
    notify_children[0] = pid;
    reapNotifications();
    try std.testing.expectEqual(@as(i32, 0), notify_children[0]);
    try std.testing.expectEqual(linux.E.CHILD, linux.errno(linux.waitpid(pid, &status, linux.W.NOHANG)));
}
