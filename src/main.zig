const std = @import("std");
const builtin = @import("builtin");

const Platform = @import("platform/platform.zig");
const Debug = @import("debug.zig");

const CircBuffer = @import("circbuffer.zig").CircBuffer;
const VtState = @import("vt.zig").VtState;
const Draw = @import("draw.zig");
const TypeCtx = @import("type.zig").Context;
const Scheme = @import("scheme.zig");
const Select = @import("select.zig");
const Link = @import("link.zig");
const Key = @import("key.zig");

const Startup = @import("startup.zig");
const FontSource = @import("fontsource.zig");
const fontMatchPath = FontSource.matchPath;
const resolveFamilyFile = FontSource.resolveFamilyFile;
const loadFontPath = FontSource.loadFile;
const velocitty_font_load = FontSource.velocitty_font_load;
const velocitty_font_free = FontSource.velocitty_font_free;

const FontBlob = struct {
    bytes: []u8,
    index: u32 = 0,
    style: @import("type.zig").Style = .{},
    deferred: bool = false,
    emoji_only: bool = false,
    exact: bool = true,
    mapped: bool = false,
    io: ?std.Io = null,
};

fn deferFont(io: std.Io, gpa: std.mem.Allocator, out: *std.ArrayList(FontBlob), name: []const u8, style: @import("type.zig").Style, exact: bool, emoji_only: bool) !void {
    for (out.items) |blob| {
        if (blob.deferred and std.ascii.eqlIgnoreCase(blob.bytes, name) and
            blob.style.bold == style.bold and blob.style.italic == style.italic and blob.exact == exact) return;
    }
    const owned = try gpa.dupe(u8, name);
    errdefer gpa.free(owned);
    try out.append(gpa, .{ .bytes = owned, .style = style, .deferred = true, .emoji_only = emoji_only, .exact = exact, .io = io });
}

fn loadFonts(io: std.Io, gpa: std.mem.Allocator, out: *std.ArrayList(FontBlob), config: *const Scheme.Config) !void {
    const family = config.family() orelse "monospace";
    const loaded = try FontSource.loadFamily(gpa, io, family, false, false, false);
    out.append(gpa, .{ .bytes = loaded.bytes, .index = loaded.index, .mapped = loaded.mapped }) catch |err| {
        loaded.deinit(gpa);
        return err;
    };
    try deferFont(io, gpa, out, family, .{ .bold = true }, false, false);
    try deferFont(io, gpa, out, family, .{ .italic = true }, false, false);
    try deferFont(io, gpa, out, family, .{ .bold = true, .italic = true }, false, false);
    for (config.fallbackFamilies()) |*name| try deferFont(io, gpa, out, name.slice(), .{}, true, false);
    for (FontSource.fallback_families) |name| try deferFont(io, gpa, out, name, .{}, true, FontSource.isEmojiFamily(name));
}

fn loadNativeFonts(gpa: std.mem.Allocator, out: *std.ArrayList(FontBlob), config: *const Scheme.Config) !void {
    return loadFonts(std.Io.Threaded.global_single_threaded.io(), gpa, out, config);
}

fn bindFonts(gpa: std.mem.Allocator, type_ctx: *TypeCtx, blobs: []const FontBlob) !void {
    _ = gpa;
    type_ctx.clearFonts();
    for (blobs) |blob| {
        if (blob.deferred) {
            try type_ctx.addLazyFont(blob.io.?, blob.bytes, .{ .style = blob.style, .emoji_only = blob.emoji_only }, blob.exact, FontSource.loadFamily);
        } else {
            _ = try type_ctx.addFont(blob.bytes, .{ .style = blob.style, .index = blob.index });
        }
    }
    if (type_ctx.primary == null) return error.InvalidFont;
}

fn pointsToPixels(pt: f32, dpi: f32) f32 {
    return @max(1, pt * dpi / 72.0);
}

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

fn parseFocusedScale(json: []const u8) ?f32 {
    return parseFocusedFloat(json, "\"scale\":");
}

const HyprMonitor = struct {
    scale: ?f32 = null,
    hz: ?u32 = null,
};

fn hyprlandRequest(request: []const u8, reply: []u8) ?[]const u8 {
    if (builtin.os.tag != .linux) return null;
    const linux = std.os.linux;
    const env = @import("env.zig");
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

fn hyprlandFocusedMonitor() HyprMonitor {
    var reply: [64 * 1024]u8 = undefined;
    const json = hyprlandRequest("j/monitors", &reply) orelse return .{};
    var mon: HyprMonitor = .{};
    if (parseFocusedScale(json)) |scale| {
        if (scale >= 0.25 and scale <= 8) mon.scale = scale;
    }
    if (parseFocusedFloat(json, "\"refreshRate\":")) |hz| {
        if (hz >= 20 and hz <= 500) mon.hz = @max(1, @as(u32, @intFromFloat(@round(hz))));
    }
    return mon;
}

fn envScale(name: [:0]const u8) ?f32 {
    const p = @import("env.zig").get(name) orelse return null;
    const n = std.fmt.parseFloat(f32, p) catch return null;
    if (n < 0.25 or n > 8) return null;
    return n;
}

fn gdkScale() f32 {
    return envScale("GDK_SCALE") orelse envScale("QT_SCALE_FACTOR") orelse 1;
}

fn uiScale() f32 {
    if (hyprlandFocusedMonitor().scale) |s| return s;
    return gdkScale();
}

var scale_cache: f32 = 0;
var scale_cache_ms: i64 = 0;

fn uiScaleCached(io: std.Io, force: bool) f32 {
    const now_ms: i64 = @intCast(@divTrunc(std.Io.Timestamp.now(io, .awake).nanoseconds, 1_000_000));
    if (!force and scale_cache != 0 and now_ms -| scale_cache_ms < 500) return scale_cache;
    scale_cache = uiScale();
    scale_cache_ms = now_ms;
    return scale_cache;
}

fn scaleChanged(a: f32, b: f32) bool {
    return @abs(a - b) > 0.01;
}

/// CSS/Wayland px: 1px = 1/96 in, times the compositor scale. X11 mm-DPI is the
/// panel's physical density and does not move when the Wayland scale changes
/// (`xwayland.force_zero_scaling`), so it must not be the font baseline.
fn fontPixels(config: Scheme.Config, scale: f32) f32 {
    const pt: f32 = if (config.font_size > 0) config.font_size else 8;
    const s = if (std.math.isFinite(scale) and scale >= 0.25) scale else 1;
    return pointsToPixels(pt, 96.0 * s);
}

fn scalePx(v: u32, scale: f32) u32 {
    if (v == 0) return 0;
    const s = if (std.math.isFinite(scale) and scale > 0) scale else 1;
    return @max(1, @as(u32, @intFromFloat(@round(@as(f32, @floatFromInt(v)) * s))));
}

fn cellMetrics(type_ctx: *TypeCtx, size_px: f32, cell_w: *u32, cell_h: *u32) void {
    if (type_ctx.metrics(size_px)) |m| {
        const h = m.ascender - m.descender + m.line_gap;
        cell_h.* = @max(1, @as(u32, @intFromFloat(@ceil(h))));
    } else |_| {}
    if (type_ctx.glyph('M', size_px)) |g| {
        cell_w.* = @max(1, @as(u32, @intFromFloat(@ceil(g.advance))));
    } else |_| {}
}

fn applyMetrics(
    type_ptr: ?*TypeCtx,
    size_px: f32,
    scale: f32,
    base_pad: u32,
    cell_w: *u32,
    cell_h: *u32,
    pad_px: *u32,
) void {
    cell_w.* = scalePx(8, scale);
    cell_h.* = scalePx(16, scale);
    pad_px.* = scalePx(base_pad, scale);
    if (type_ptr) |ctx| cellMetrics(ctx, size_px, cell_w, cell_h);
}

fn syncGrid(
    window: anytype,
    term: *VtState,
    frame: *Draw.Frame,
    pty: anytype,
    cols: *u16,
    rows: *u16,
    cell_w: u32,
    cell_h: u32,
    pad_px: u32,
) !void {
    term.cell_px_w = @intCast(@min(cell_w, std.math.maxInt(u16)));
    term.cell_px_h = @intCast(@min(cell_h, std.math.maxInt(u16)));
    const fb = window.framebuffer();
    term.win_px_w = @intCast(@min(fb.width, std.math.maxInt(u16)));
    term.win_px_h = @intCast(@min(fb.height, std.math.maxInt(u16)));
    const next = gridDims(fb.width, fb.height, cell_w, cell_h, pad_px);
    const new_fw = @as(u32, next.cols) * cell_w;
    const new_fh = @as(u32, next.rows) * cell_h;

    if (next.cols != cols.* or next.rows != rows.*) {
        try term.resize(next.cols, next.rows);
        cols.* = next.cols;
        rows.* = next.rows;
        pty.setWinsize(.{
            .cols = cols.*,
            .rows = rows.*,
            .px_w = @intCast(@min(fb.width, std.math.maxInt(u16))),
            .px_h = @intCast(@min(fb.height, std.math.maxInt(u16))),
        });
        if (term.flags.size_notifications) {
            term.respondFmt("\x1b[48;{d};{d};{d};{d}t", .{ rows.*, cols.*, fb.height, fb.width });
        }
        frame.invalidate();
    }
    if (frame.width != new_fw or frame.height != new_fh) {
        try frame.resize(new_fw, new_fh);
        frame.invalidate();
    }
}

fn flushReply(pty: *Platform.Pty, term: *VtState) void {
    if (term.reply.items.len == 0) return;
    pty.write(term.reply.items);
    term.reply.clearRetainingCapacity();
}

fn zcopy(buf: []u8, src: []const u8) [:0]u8 {
    const n = @min(src.len, buf.len - 1);
    @memcpy(buf[0..n], src[0..n]);
    buf[n] = 0;
    return buf[0..n :0];
}

fn drainHost(window: *Platform.Window, term: *VtState, allocator: std.mem.Allocator) void {
    window.setAllMotion(term.mouse == .any);
    if (term.title_dirty) {
        var buf: [256]u8 = undefined;
        window.setTitle(zcopy(&buf, term.title.items));
        term.title_dirty = false;
    }
    if (term.app_id_dirty) {
        var buf: [128]u8 = undefined;
        window.setClass(zcopy(&buf, term.app_id.items));
        term.app_id_dirty = false;
    }
    if (term.pointer_dirty) {
        window.setPointer(term.pointer);
        term.pointer_dirty = false;
    }
    if (term.clip_kind != 0) {
        if (term.clip_kind & 1 != 0) window.setClipboard(term.clip.items);
        if (term.clip_kind & 2 != 0) window.setPrimary(term.clip.items);
        term.clip_kind = 0;
        term.clip.clearRetainingCapacity();
    }
    if (term.notify_pending) {
        spawnNotify(allocator, term.notify_title.items, term.notify_body.items);
        term.notify_pending = false;
        term.notify_title.clearRetainingCapacity();
        term.notify_body.clearRetainingCapacity();
    }
}

var notify_children: [64]std.os.linux.pid_t = @splat(0);

fn reapNotifications() void {
    if (builtin.os.tag != .linux) return;
    for (&notify_children) |*pid| {
        if (pid.* == 0) continue;
        var status: i32 = 0;
        const rc = std.os.linux.waitpid(pid.*, &status, std.os.linux.W.NOHANG);
        const err = std.os.linux.errno(rc);
        if ((err == .SUCCESS and rc != 0) or err == .CHILD) pid.* = 0;
    }
}

fn spawnNotify(_: std.mem.Allocator, title: []const u8, body: []const u8) void {
    if (builtin.os.tag != .linux) return;
    reapNotifications();
    const slot = for (&notify_children) |*pid| {
        if (pid.* == 0) break pid;
    } else return;
    const t = if (title.len == 0) "Velocitty" else title;
    var tbuf: [128]u8 = undefined;
    var bbuf: [512]u8 = undefined;
    const tz = zcopy(&tbuf, t);
    const bz = zcopy(&bbuf, body);
    const rc = std.os.linux.fork();
    const errno = std.os.linux.errno(rc);
    if (errno != .SUCCESS) return;
    if (rc != 0) {
        slot.* = @intCast(rc);
        return;
    }
    const argv = [_:null]?[*:0]const u8{ "notify-send", "--", tz, bz, null };
    const envp: [*:null]const ?[*:0]const u8 = @ptrCast(std.c.environ);
    _ = std.c.execve("/usr/bin/notify-send", &argv, envp);
    std.os.linux.exit(127);
}

/// Opening links needs `xdg-open`: Linux only. Elsewhere Ctrl+click
/// selects as usual and no hand pointer shows.
const can_open_links = builtin.os.tag == .linux;

/// Hand a link target to the desktop after `Link.openTarget`'s checks; a
/// local file must also not be executable (a symlink is judged by its
/// target), since its handler may run it rather than show it.
fn openLink(uri: []const u8) void {
    if (!can_open_links) return;
    const linux = std.os.linux;
    var uts: linux.utsname = undefined;
    const host: []const u8 = if (linux.errno(linux.uname(&uts)) == .SUCCESS)
        std.mem.sliceTo(&uts.nodename, 0)
    else
        "";
    var buf: [Link.Table.max_uri]u8 = undefined;
    const target = Link.openTarget(uri, host, &buf) orelse return;
    if (std.ascii.startsWithIgnoreCase(target, "file:")) {
        var pbuf: [Link.Table.max_uri + 1]u8 = undefined;
        const path = Link.fileTarget(target, &pbuf) orelse return;
        var st: linux.Statx = undefined;
        const rc = linux.statx(linux.AT.FDCWD, path.ptr, 0, .{ .TYPE = true, .MODE = true }, &st);
        if (linux.errno(rc) != .SUCCESS) return;
        const dir = linux.S.ISDIR(st.mode);
        if (!dir and st.mode & 0o111 != 0) return;
    }
    spawnDetached(&.{ "xdg-open", target });
}

/// Run `argv[0]` (found on PATH) with stdio on /dev/null and no other
/// inherited descriptors, in its own session and reparented to init, so it
/// neither holds the PTY nor needs reaping. Everything that could allocate
/// happens before `fork`: worker threads may hold allocator locks.
fn spawnDetached(argv: []const []const u8) void {
    if (builtin.os.tag != .linux) return;
    const linux = std.os.linux;
    var bufs: [2][Link.Table.max_uri + 1]u8 = undefined;
    var ptrs: [3:null]?[*:0]const u8 = @splat(null);
    if (argv.len == 0 or argv.len > bufs.len) return;
    for (argv, 0..) |arg, i| {
        if (arg.len >= bufs[i].len) return;
        ptrs[i] = zcopy(&bufs[i], arg).ptr;
    }
    var path_buf: [4096]u8 = undefined;
    const file = findOnPath(argv[0], &path_buf) orelse return;
    const envp: [*:null]const ?[*:0]const u8 = @ptrCast(std.c.environ);
    const rc = linux.fork();
    if (linux.errno(rc) != .SUCCESS) return;
    if (rc != 0) {
        // The intermediate child exits at once after forking the real one.
        var status: i32 = 0;
        while (linux.errno(linux.waitpid(@intCast(rc), &status, 0)) == .INTR) {}
        return;
    }
    _ = linux.setsid();
    const grandchild = linux.fork();
    if (linux.errno(grandchild) != .SUCCESS or grandchild != 0) linux.exit(0);
    const null_fd = linux.open("/dev/null", .{ .ACCMODE = .RDWR }, 0);
    if (linux.errno(null_fd) == .SUCCESS) {
        const fd: i32 = @intCast(null_fd);
        _ = linux.dup2(fd, 0);
        _ = linux.dup2(fd, 1);
        _ = linux.dup2(fd, 2);
    }
    if (linux.errno(linux.syscall3(.close_range, 3, std.math.maxInt(u32), 0)) != .SUCCESS) {
        // Pre-5.9 kernels or a filter: close what a terminal plausibly holds.
        var fd: i32 = 3;
        while (fd < 4096) : (fd += 1) _ = linux.close(fd);
    }
    _ = linux.execve(file, &ptrs, envp);
    linux.exit(127);
}

/// `name` resolved against $PATH to an executable file, NUL-terminated in `buf`.
fn findOnPath(name: []const u8, buf: *[4096]u8) ?[*:0]const u8 {
    if (std.mem.indexOfScalar(u8, name, '/') != null) return zcopy(buf, name).ptr;
    const path = std.mem.span(std.c.getenv("PATH") orelse return null);
    var it = std.mem.tokenizeScalar(u8, path, ':');
    while (it.next()) |dir| {
        if (dir.len + 1 + name.len >= buf.len) continue;
        @memcpy(buf[0..dir.len], dir);
        buf[dir.len] = '/';
        @memcpy(buf[dir.len + 1 ..][0..name.len], name);
        buf[dir.len + 1 + name.len] = 0;
        const z: [*:0]const u8 = @ptrCast(buf);
        if (std.c.access(z, std.c.X_OK) == 0) return z;
    }
    return null;
}

fn layoutIfNeeded(
    need_layout: *bool,
    need_draw: *bool,
    io: std.Io,
    config: Scheme.Config,
    scale: *f32,
    size_px: *f32,
    type_ptr: ?*TypeCtx,
    cell_w: *u32,
    cell_h: *u32,
    pad_px: *u32,
    eloop: *EventLoop,
    window: *Platform.Window,
    term: *VtState,
    frame: *Draw.Frame,
    pty: *Platform.Pty,
    cols: *u16,
    rows: *u16,
) !void {
    if (!need_layout.*) return;
    const next_scale = if (builtin.os.tag == .linux) uiScaleCached(io, false) else window.scale();
    var changed = false;
    if (scaleChanged(next_scale, scale.*)) {
        scale.* = next_scale;
        size_px.* = fontPixels(config, scale.*);
        applyMetrics(type_ptr, size_px.*, scale.*, config.pad_px, cell_w, cell_h, pad_px);
        eloop.cell_w = cell_w.*;
        eloop.cell_h = cell_h.*;
        eloop.pad_px = pad_px.*;
        frame.invalidate();
        changed = true;
    }
    const old_cols = cols.*;
    const old_rows = rows.*;
    const old_fw = frame.width;
    const old_fh = frame.height;
    try syncGrid(window, term, frame, pty, cols, rows, cell_w.*, cell_h.*, pad_px.*);
    need_layout.* = false;
    if (changed or cols.* != old_cols or rows.* != old_rows or frame.width != old_fw or frame.height != old_fh) {
        need_draw.* = true;
    }
}

fn loadConfig(io: std.Io, gpa: std.mem.Allocator) Scheme.Config {
    return Scheme.load(io, gpa);
}

var reload_requested = std.atomic.Value(bool).init(false);

fn installReloadSignal() void {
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

fn gridDims(px_w: u32, px_h: u32, cell_w: u32, cell_h: u32, pad: u32) struct { cols: u16, rows: u16 } {
    const cw = @max(cell_w, 1);
    const ch = @max(cell_h, 1);
    const inner_w = px_w -| (2 * pad);
    const inner_h = px_h -| (2 * pad);
    return .{
        .cols = @intCast(@max(1, inner_w / cw)),
        .rows = @intCast(@max(1, inner_h / ch)),
    };
}

fn padColor(term: *const VtState) u32 {
    const c = if (term.flags.reverse) term.scheme.fg else term.scheme.bg;
    return Draw.Frame.pack(c);
}

/// Copies the frame into the window buffer and presents it. While the window
/// buffer, layout and pad color match the last full present, only the frame's
/// damaged rows are copied and presented; anything else is a full blit.
const Presenter = struct {
    pixels: ?[*]u32 = null,
    dst_w: u32 = 0,
    dst_h: u32 = 0,
    stride: u32 = 0,
    src_w: u32 = 0,
    src_h: u32 = 0,
    bg: u32 = 0,
    /// Set on expose/resize: the window may not hold the last present.
    force: bool = true,

    fn present(self: *Presenter, window: *Platform.Window, frame: *const Draw.Frame, bg: u32) void {
        const fb = window.framebuffer();
        const same = !self.force and self.pixels == fb.pixels.ptr and self.dst_w == fb.width and
            self.dst_h == fb.height and self.stride == fb.stride and self.src_w == frame.width and
            self.src_h == frame.height and self.bg == bg;
        if (!same) {
            blitFrame(fb, frame, bg);
            window.present();
            self.* = .{
                .pixels = fb.pixels.ptr,
                .dst_w = fb.width,
                .dst_h = fb.height,
                .stride = fb.stride,
                .src_w = frame.width,
                .src_h = frame.height,
                .bg = bg,
                .force = false,
            };
            return;
        }
        if (!frame.damaged()) return;
        const y0: u32 = if (frame.dirty_full) 0 else frame.dirty_y;
        const h: u32 = if (frame.dirty_full) frame.height else frame.dirty_h;
        const o = frameOrigin(fb, frame);
        const rows = @min(h, o.h -| y0);
        var y: u32 = 0;
        while (y < rows) : (y += 1) {
            const d = fb.pixels[(y0 + y + o.y) * fb.stride + o.x ..][0..o.w];
            const src = frame.pixels[(y0 + y) * frame.width ..][0..o.w];
            @memcpy(d, src);
        }
        window.presentRect(o.y + y0, rows);
    }
};

const Origin = struct { x: u32, y: u32, w: u32, h: u32 };

/// Frame placement inside the window buffer: centered, clipped.
fn frameOrigin(dst: *const Platform.Framebuffer, src: *const Draw.Frame) Origin {
    const ox: u32 = if (dst.width > src.width) (dst.width - src.width) / 2 else 0;
    const oy: u32 = if (dst.height > src.height) (dst.height - src.height) / 2 else 0;
    return .{ .x = ox, .y = oy, .w = @min(dst.width -| ox, src.width), .h = @min(dst.height -| oy, src.height) };
}

fn blitFrame(dst: *Platform.Framebuffer, src: *const Draw.Frame, bg: u32) void {
    const o = frameOrigin(dst, src);
    if (o.x == 0 and o.y == 0 and o.w == dst.width and o.w == src.width and o.h == dst.height and o.h == src.height and dst.stride == src.width) {
        @memcpy(dst.pixels, src.pixels);
        return;
    }
    // Pad only outside the frame, then copy the frame rows.
    var y: u32 = 0;
    while (y < dst.height) : (y += 1) {
        const row = dst.pixels[y * dst.stride ..][0..dst.width];
        if (y < o.y or y >= o.y + o.h or o.w == 0) {
            @memset(row, bg);
            continue;
        }
        @memset(row[0..o.x], bg);
        @memcpy(row[o.x..][0..o.w], src.pixels[(y - o.y) * src.width ..][0..o.w]);
        @memset(row[o.x + o.w ..], bg);
    }
}

fn cellAt(px: i32, cell: u32, max_cells: u16) u16 {
    if (cell == 0 or px < 0) return 1;
    const c = @as(u32, @intCast(px)) / cell + 1;
    return @intCast(@min(c, @as(u32, max_cells)));
}

const MouseReport = struct {
    btn: u16,
    press: bool,
    motion: bool,
    x: i32,
    y: i32,
    mods: Platform.Event.KeyMod,
};

fn encodeMouse(
    term: *const VtState,
    r: MouseReport,
    ox: u32,
    oy: u32,
    cell_w: u32,
    cell_h: u32,
    buf: *[64]u8,
) []const u8 {
    var btn = r.btn;
    if (r.mods.shift) btn += 4;
    if (r.mods.alt) btn += 8;
    if (r.mods.ctrl) btn += 16;
    if (r.motion) btn += 32;

    const rel_x = r.x - @as(i32, @intCast(ox));
    const rel_y = r.y - @as(i32, @intCast(oy));
    const final: u8 = if (term.flags.mouse_sgr or term.flags.mouse_pixels) (if (r.press or r.motion) 'M' else 'm') else 'M';

    if (term.flags.mouse_pixels) {
        const x: u32 = @intCast(@max(1, rel_x + 1));
        const y: u32 = @intCast(@max(1, rel_y + 1));
        return std.fmt.bufPrint(buf, "\x1b[<{d};{d};{d}{c}", .{ btn, x, y, final }) catch "";
    }

    const col = cellAt(rel_x, cell_w, term.cols);
    const row = cellAt(rel_y, cell_h, term.rows);
    if (term.flags.mouse_sgr) {
        return std.fmt.bufPrint(buf, "\x1b[<{d};{d};{d}{c}", .{ btn, col, row, final }) catch "";
    }
    if (term.flags.mouse_urxvt) {
        const b = 32 + (if (r.press or r.motion) btn else @as(u16, 3));
        return std.fmt.bufPrint(buf, "\x1b[{d};{d};{d}M", .{ b, col, row }) catch "";
    }
    if (col > 223 or row > 223) return "";
    const legacy: u16 = if (r.press or r.motion) btn else 3;
    buf[0] = 0x1b;
    buf[1] = '[';
    buf[2] = 'M';
    buf[3] = @intCast(@min(legacy + 32, 255));
    buf[4] = @intCast(col + 32);
    buf[5] = @intCast(row + 32);
    return buf[0..6];
}

fn textLen(text: [64]u8) usize {
    return std.mem.indexOfScalar(u8, &text, 0) orelse text.len;
}

const EventLoop = struct {
    window: *Platform.Window,
    pty: *Platform.Pty,
    term: *VtState,
    frame: *Draw.Frame,
    allocator: std.mem.Allocator,
    cols: *u16,
    rows: *u16,
    cell_w: u32,
    cell_h: u32,
    pad_px: u32,
    running: *bool,
    need_draw: *bool,
    need_layout: *bool,
    presenter: Presenter = .{},
    sel: Select.State = .{},
    dragging: bool = false,
    drag_moved: bool = false,
    clicks: u8 = 0,
    click_time: u32 = 0,
    click_col: u16 = 0,
    click_row: u16 = 0,
    mouse_held: u8 = 0,
    /// The hand pointer is up: Ctrl is held over a link.
    link_hover: bool = false,

    fn pump(ptr: *anyopaque) void {
        const self: *EventLoop = @ptrCast(@alignCast(ptr));
        self.drain();
        self.pty.flush();
    }

    fn drain(self: *EventLoop) void {
        var ev: Platform.Event = undefined;
        while (self.window.pollEvent(&ev)) {
            self.dispatch(ev);
        }
    }

    fn dispatch(self: *EventLoop, ev: Platform.Event) void {
        switch (ev) {
            .quit => self.running.* = false,
            .resize => {
                self.clearSel();
                self.need_layout.* = true;
                self.need_draw.* = true;
                self.presenter.force = true;
            },

            .redraw => {
                self.need_draw.* = true;
                self.presenter.force = true;
            },
            .focus_gained => {
                self.resetMouse();
                self.need_layout.* = true;
                if (self.term.flags.focus_event) self.pty.write("\x1b[I");
                self.term.setVisible(true);
                flushReply(self.pty, self.term);
            },

            .focus_lost => {
                self.resetMouse();
                if (self.term.flags.focus_event) self.pty.write("\x1b[O");
                self.term.setVisible(false);
                flushReply(self.pty, self.term);
            },

            .key_press => |k| {
                self.followOutput();
                self.clearSel();
                var buf: [64]u8 = undefined;
                const bytes = Key.encode(
                    k.key,
                    k.mods,
                    self.term.flags.app_cursor,
                    self.term.kitty_kbd[self.term.kitty_kbd_idx],
                    self.term.modify_other_keys,
                    k.cp,
                    &buf,
                );
                if (bytes.len != 0) self.pty.write(bytes);
            },
            .mouse_down => |m| self.onMouseDown(m),
            .mouse_up => |m| self.onMouseUp(m),
            .mouse_move => |m| self.onMouseMove(m),
            .copy_request => self.copyClipboard(),
            .mouse_wheel => |w| {
                const ticks: u8 = @max(1, w.steps);
                var t: u8 = 0;
                if (self.term.mouse != .off) {
                    while (t < ticks) : (t += 1) {
                        self.reportMouse(.{ .btn = if (w.up) 64 else 65, .press = true, .motion = false, .x = w.x, .y = w.y, .mods = w.mods });
                    }
                } else if (self.term.which == 1) {
                    const key: Platform.Event.KeyCode = if (w.up) .arrow_up else .arrow_down;
                    var buf: [64]u8 = undefined;
                    const bytes = Key.encode(
                        key,
                        w.mods,
                        self.term.flags.app_cursor,
                        self.term.kitty_kbd[self.term.kitty_kbd_idx],
                        self.term.modify_other_keys,
                        0,
                        &buf,
                    );
                    while (t < ticks) : (t += 1) {
                        if (bytes.len != 0) self.pty.write(bytes);
                    }
                } else {
                    const delta: i32 = if (w.up) @as(i32, ticks) else -@as(i32, ticks);
                    self.term.viewScroll(delta);
                    self.need_draw.* = true;
                }
            },
            .paste_request => |src| self.window.requestPasteFrom(src),
            .paste => |text| {
                self.followOutput();
                writePaste(self.pty, self.term, self.allocator, text);
            },
            .text_input => |text| {
                Startup.mark(.key);
                const n = textLen(text);
                if (n == 1 and text[0] == 0x7f) {
                    // Lone DEL is tty erase (backspace). Forward delete is CSI 3~.
                    self.followOutput();
                    self.clearSel();
                    var buf: [64]u8 = undefined;
                    const bytes = Key.encode(.delete, .{}, self.term.flags.app_cursor, self.term.kitty_kbd[self.term.kitty_kbd_idx], self.term.modify_other_keys, 0, &buf);
                    if (bytes.len != 0) self.pty.write(bytes);
                } else if (n != 0) {
                    self.followOutput();
                    self.clearSel();
                    self.writeText(text[0..n]);
                }
            },
            else => {},
        }
    }

    fn writeText(self: *EventLoop, text: []const u8) void {
        writeKeyboardText(self.pty, text, self.term.kitty_kbd[self.term.kitty_kbd_idx]);
    }

    fn inside(self: *const EventLoop, x: i32, y: i32) bool {
        const fb = self.window.framebuffer();
        return x >= 0 and y >= 0 and x < @as(i32, @intCast(fb.width)) and y < @as(i32, @intCast(fb.height));
    }

    fn hit(self: *const EventLoop, x: i32, y: i32) Select.Point {
        const fb = self.window.framebuffer();
        const ox: i32 = if (fb.width > self.frame.width) @intCast((fb.width - self.frame.width) / 2) else 0;
        const oy: i32 = if (fb.height > self.frame.height) @intCast((fb.height - self.frame.height) / 2) else 0;
        return .{
            .col = clampCell(x - ox, self.cell_w, self.term.cols),
            .row = clampCell(y - oy, self.cell_h, self.term.rows),
        };
    }

    fn reportMouse(self: *EventLoop, r: MouseReport) void {
        const fb = self.window.framebuffer();
        const ox: u32 = if (fb.width > self.frame.width) (fb.width - self.frame.width) / 2 else 0;
        const oy: u32 = if (fb.height > self.frame.height) (fb.height - self.frame.height) / 2 else 0;
        var buf: [64]u8 = undefined;
        const bytes = encodeMouse(self.term, r, ox, oy, self.cell_w, self.cell_h, &buf);
        if (bytes.len != 0) self.pty.write(bytes);
    }

    fn reporting(self: *const EventLoop, mods: Platform.Event.KeyMod) bool {
        return self.term.mouse != .off and !mods.shift;
    }

    fn resetMouse(self: *EventLoop) void {
        // Neither a drag nor a multi-click sequence may span focus changes.
        self.mouse_held = 0;
        self.dragging = false;
        self.clicks = 0;
    }

    fn clickKind(self: *EventLoop, p: Select.Point, time: u32) Select.Kind {
        const chained = self.clicks != 0 and p.col == self.click_col and p.row == self.click_row and time -% self.click_time < 500;
        self.clicks = if (chained) self.clicks % 3 + 1 else 1;
        self.click_time = time;
        self.click_col = p.col;
        self.click_row = p.row;
        return switch (self.clicks) {
            2 => .word,
            3 => .line,
            else => .cell,
        };
    }

    fn onMouseDown(self: *EventLoop, m: Platform.Event.Mouse) void {
        if (!self.inside(m.x, m.y)) return;
        if (self.reporting(m.mods)) {
            if (m.button >= 1 and m.button <= 3) {
                self.mouse_held = m.button;
                self.reportMouse(.{ .btn = m.button - 1, .press = true, .motion = false, .x = m.x, .y = m.y, .mods = m.mods });
            }
            return;
        }
        if (m.button == 2) {
            self.window.requestPasteFrom(.primary);
            return;
        }
        if (m.button != 1) return;
        const p = self.hit(m.x, m.y);
        if (can_open_links and m.mods.ctrl) {
            var buf: [Link.Table.max_uri]u8 = undefined;
            if (self.linkTarget(p, &buf)) |uri| {
                openLink(uri);
                return;
            }
        }
        const kind = self.clickKind(p, m.time);
        if (m.mods.shift and self.sel.on) {
            self.sel.drag(self.term, p.col, p.row);
        } else {
            self.sel.grab(self.term, p.col, p.row, kind);
        }
        self.dragging = true;
        self.drag_moved = kind != .cell;
        self.need_draw.* = true;
    }

    fn onMouseMove(self: *EventLoop, m: Platform.Event.Mouse) void {
        if (!self.dragging and !self.inside(m.x, m.y)) {
            self.setLinkHover(false);
            return;
        }
        // Over a link while a click would open it: Ctrl held, no reporting
        // app owns the click (or Shift overrides it) and no drag under way.
        var buf: [Link.Table.max_uri]u8 = undefined;
        self.setLinkHover(can_open_links and m.mods.ctrl and !self.dragging and !self.reporting(m.mods) and
            self.linkTarget(self.hit(m.x, m.y), &buf) != null);
        if (self.term.mouse == .any or (self.term.mouse == .drag and self.mouse_held != 0)) {
            if (!m.mods.shift) {
                const btn = motionButton(self.mouse_held);
                self.reportMouse(.{ .btn = btn, .press = true, .motion = true, .x = m.x, .y = m.y, .mods = m.mods });
                return;
            }
        }
        if (!self.dragging) return;
        const p = self.hit(m.x, m.y);
        if (p.col != self.click_col or p.row != self.click_row) self.drag_moved = true;
        const prev_a = self.sel.a;
        const prev_b = self.sel.b;
        self.sel.drag(self.term, p.col, p.row);
        if (self.sel.a.col == prev_a.col and self.sel.a.row == prev_a.row and
            self.sel.b.col == prev_b.col and self.sel.b.row == prev_b.row) return;
        self.need_draw.* = true;
    }

    fn onMouseUp(self: *EventLoop, m: Platform.Event.Mouse) void {
        if (self.reporting(m.mods) and m.button >= 1 and m.button <= 3) {
            self.reportMouse(.{ .btn = m.button - 1, .press = false, .motion = false, .x = m.x, .y = m.y, .mods = m.mods });
            if (self.mouse_held == m.button) self.mouse_held = 0;
            return;
        }
        if (m.button != 1 or !self.dragging) return;
        self.dragging = false;
        const p = self.hit(m.x, m.y);
        self.sel.drag(self.term, p.col, p.row);
        if (!self.drag_moved and self.sel.kind == .cell) {
            self.clearSel();
            return;
        }
        self.commitPrimary();
        self.need_draw.* = true;
    }

    /// The cell's OSC 8 target, else the URL detected in the text there.
    fn linkTarget(self: *const EventLoop, p: Select.Point, buf: []u8) ?[]const u8 {
        if (Link.hyperlinkAt(self.term, p.col, p.row)) |uri| return uri;
        const span = Link.find(self.term, p.col, p.row) orelse return null;
        return Link.url(self.term, span, buf);
    }

    fn setLinkHover(self: *EventLoop, on: bool) void {
        if (on == self.link_hover) return;
        self.link_hover = on;
        // Off restores whatever the application last asked for (OSC 22).
        self.window.setPointer(if (on) 2 else self.term.pointer);
    }


    fn followOutput(self: *EventLoop) void {
        if (self.term.scrollOffset() == 0) return;
        self.term.viewBottom();
        self.need_draw.* = true;
    }

    fn clearSel(self: *EventLoop) void {
        if (!self.sel.on and !self.dragging) return;
        self.sel.clear();
        self.dragging = false;
        self.need_draw.* = true;
    }

    fn commitPrimary(self: *EventLoop) void {
        const text = Select.copyAlloc(self.allocator, self.term, self.sel) catch return;
        defer self.allocator.free(text);
        if (text.len == 0) return;
        self.window.setPrimary(text);
    }

    fn copyClipboard(self: *EventLoop) void {
        if (!self.sel.on) return;
        const text = Select.copyAlloc(self.allocator, self.term, self.sel) catch return;
        defer self.allocator.free(text);
        if (text.len == 0) return;
        self.window.setClipboard(text);
    }
};

fn clampCell(px: i32, cell: u32, max_cells: u16) u16 {
    if (max_cells == 0) return 0;
    if (px < 0) return 0;
    const c = @as(u32, @intCast(px)) / @max(cell, 1);
    return @intCast(@min(c, @as(u32, max_cells - 1)));
}

fn motionButton(held: u8) u16 {
    return if (held != 0) held - 1 else 3;
}

fn writeKeyboardText(pty: anytype, text: []const u8, flags: u16) void {
    if (flags & 8 == 0) {
        pty.write(text);
        return;
    }
    var i: usize = 0;
    while (i < text.len) {
        const cp: u21 = if (text[i] < 0x80) blk: {
            const ascii = text[i];
            i += 1;
            break :blk ascii;
        } else @import("simd.zig").decodeUtf8Step(text, &i) orelse continue;
        var buf: [64]u8 = undefined;
        const bytes = std.fmt.bufPrint(&buf, "\x1b[{d}u", .{cp}) catch unreachable;
        pty.write(bytes);
    }
}

fn writePaste(pty: anytype, term: *const VtState, allocator: std.mem.Allocator, raw: []const u8) void {
    // Never fall back to unfiltered input on allocation failure.
    const buf = allocator.alloc(u8, raw.len) catch return;
    defer allocator.free(buf);
    const n = sanitizePaste(buf, raw);
    if (term.flags.bracket_paste) pty.write("\x1b[200~");
    if (n != 0) pty.write(buf[0..n]);
    if (term.flags.bracket_paste) pty.write("\x1b[201~");
}

fn sanitizePaste(buf: []u8, raw: []const u8) usize {
    var n: usize = 0;
    for (raw) |b| {
        // Strip escape/control injection, retaining tabs and normalized newlines.
        if ((b < 0x20 and b != '\n' and b != '\r' and b != '\t') or b == 0x7f) continue;
        if (b == '\n') {
            if (n == 0 or buf[n - 1] != '\r') {
                buf[n] = '\r';
                n += 1;
            }
            continue;
        }
        buf[n] = b;
        n += 1;
    }
    return n;
}

const Cli = struct {
    title: [:0]const u8 = "Velocitty",
    class: [:0]const u8 = "velocitty",
    cwd: ?[:0]const u8 = null,
    cmd: []const [*:0]const u8 = &.{},
};

fn takePrefixed(arg: [:0]const u8, prefix: []const u8) ?[:0]const u8 {
    if (!std.mem.startsWith(u8, arg, prefix)) return null;
    return arg[prefix.len..];
}

fn parseCli(argv: []const [*:0]const u8) Cli {
    var cli: Cli = .{};
    var i: usize = 1;
    while (i < argv.len) : (i += 1) {
        const a = std.mem.span(argv[i]);
        if (std.mem.eql(u8, a, "-e") or std.mem.eql(u8, a, "--")) {
            cli.cmd = argv[i + 1 ..];
            break;
        } else if (takePrefixed(a, "--class=")) |v| {
            cli.class = v;
        } else if (std.mem.eql(u8, a, "--class") and i + 1 < argv.len) {
            i += 1;
            cli.class = std.mem.span(argv[i]);
        } else if (takePrefixed(a, "--title=")) |v| {
            cli.title = v;
        } else if (std.mem.eql(u8, a, "--title") and i + 1 < argv.len) {
            i += 1;
            cli.title = std.mem.span(argv[i]);
        } else if (takePrefixed(a, "--working-directory=")) |v| {
            cli.cwd = v;
        } else if (std.mem.eql(u8, a, "--working-directory") and i + 1 < argv.len) {
            i += 1;
            cli.cwd = std.mem.span(argv[i]);
        }
    }
    return cli;
}

pub fn main(init: std.process.Init.Minimal) !void {
    Startup.init();
    Startup.mark(.main);
    // Debug builds check for leaks; release builds use libc malloc, which
    // reuses freed large blocks (image transfers) instead of mapping and
    // faulting in fresh pages for each one.
    var gpa = std.heap.DebugAllocator(.{}){};
    defer if (builtin.mode == .debug) {
        _ = gpa.deinit();
    };
    const allocator = if (builtin.mode == .debug) gpa.allocator() else std.heap.c_allocator;
    var args_arena = std.heap.ArenaAllocator.init(allocator);
    defer args_arena.deinit();
    const args = try init.args.toSlice(args_arena.allocator());
    const argv = try args_arena.allocator().alloc([*:0]const u8, args.len);
    for (args, 0..) |arg, i| argv[i] = arg.ptr;
    const cli = parseCli(argv);

    // Empty environ makes fc-match ignore Omarchy's fonts.conf (and ~/.local/share/fonts).
    var io = std.Io.Threaded.init(allocator, .{ .environ = init.environ });
    defer io.deinit();

    installReloadSignal();

    var config = loadConfig(io.io(), allocator);
    Startup.mark(.config);
    const hypr = hyprlandFocusedMonitor();
    Startup.mark(.monitor);
    var display_hz: u32 = hypr.hz orelse 60;
    var hz: u32 = display_hz;
    var scale: f32 = hypr.scale orelse gdkScale();
    scale_cache = scale;
    scale_cache_ms = @intCast(@divTrunc(std.Io.Timestamp.now(io.io(), .awake).nanoseconds, 1_000_000));
    var pad_px: u32 = scalePx(config.pad_px, scale);

    var cols: u16 = 80;
    var rows: u16 = 24;
    var cell_w: u32 = scalePx(8, scale);
    var cell_h: u32 = scalePx(16, scale);
    var size_px: f32 = fontPixels(config, scale);

    var type_ctx: TypeCtx = try TypeCtx.init(allocator, .{
        .atlas_height = 1024,
        .atlas_width = 1024,
        .cache_capacity = 2048,
        .color_emoji = true,
        .ligatures = true,
    });
    defer type_ctx.deinit();

    var font_blobs: std.ArrayList(FontBlob) = .empty;
    defer {
        for (font_blobs.items) |b| FontSource.release(allocator, b.bytes, b.mapped);
        font_blobs.deinit(allocator);
    }

    var type_ptr: ?*TypeCtx = null;
    FontSource.cache.load(io.io());
    if (loadFonts(io.io(), allocator, &font_blobs, &config)) |_| {
        bindFonts(allocator, &type_ctx, font_blobs.items) catch {};
        cellMetrics(&type_ctx, size_px, &cell_w, &cell_h);
        type_ptr = &type_ctx;
    } else |_| {
        Scheme.report("no usable font for \"{s}\"; drawing without glyphs", .{config.family() orelse "monospace"});
    }
    Startup.mark(.fonts);

    var px_w = @as(u32, cols) * cell_w + 2 * pad_px;
    var px_h = @as(u32, rows) * cell_h + 2 * pad_px;
    var window = try Platform.Window.open(allocator, cli.title, cli.class, px_w, px_h);
    defer window.close();
    Startup.mark(.window);
    if (builtin.os.tag == .macos) {
        const rate = window.refreshRate();
        if (rate != 0) display_hz = rate;
        hz = display_hz;
    }
    if (builtin.os.tag == .linux) {
        px_w = window.framebuffer().width;
        px_h = window.framebuffer().height;
        const fit = gridDims(px_w, px_h, cell_w, cell_h, pad_px);
        cols = fit.cols;
        rows = fit.rows;
    }

    var pty: Platform.Pty = try Platform.Pty.open(.{
        .cols = cols,
        .rows = rows,
        .px_h = @intCast(@min(px_h, std.math.maxInt(u16))),
        .px_w = @intCast(@min(px_w, std.math.maxInt(u16))),
    }, .{ .argv = cli.cmd, .cwd = if (cli.cwd) |d| d.ptr else null });
    defer pty.close();
    Startup.mark(.pty);

    var circbuffer: CircBuffer = try CircBuffer.create(allocator, CircBuffer.default_capacity);
    defer circbuffer.destroy();

    var term: VtState = try VtState.init(allocator, cols, rows, 1000, circbuffer.storage);
    defer term.deinit();
    // Image decodes run on worker threads; a frame never waits for one.
    term.kitty.async_decode = true;
    term.applyScheme(config.scheme);
    term.grids[0].reset(cols, rows, config.scheme);
    term.grids[1].reset(cols, rows, config.scheme);
    term.cell_px_w = @intCast(@min(cell_w, std.math.maxInt(u16)));
    term.cell_px_h = @intCast(@min(cell_h, std.math.maxInt(u16)));

    var frame = try Draw.Frame.init(allocator, @as(u32, cols) * cell_w, @as(u32, rows) * cell_h);
    defer frame.deinit();
    Startup.mark(.state);

    const x_fd = window.eventFd();

    var running = true;
    var theme_stamp = Scheme.watchStamp(io.io());
    var need_draw = true;
    var need_layout = true;
    var last_alpha: u8 = 255;
    var last_ime: [4]i32 = .{ -1, -1, -1, -1 };
    var last_watch_ns: i128 = 0;
    var sync_hold: u32 = 0;
    var settle_wait: u32 = 0;
    // Config and font errors from startup, shown in-window when stderr is not visible.
    term.feedText(Scheme.takeDiagnostics());

    var eloop = EventLoop{
        .window = &window,
        .pty = &pty,
        .term = &term,
        .frame = &frame,
        .allocator = allocator,
        .cols = &cols,
        .rows = &rows,
        .cell_w = cell_w,
        .cell_h = cell_h,
        .pad_px = pad_px,
        .running = &running,
        .need_draw = &need_draw,
        .need_layout = &need_layout,
    };

    while (running) {
        reapNotifications();
        eloop.drain();

        if (!running) break;

        const now_ns: i128 = @intCast(std.Io.Timestamp.now(io.io(), .awake).nanoseconds);
        if (now_ns -| last_watch_ns >= 250_000_000) {
            last_watch_ns = now_ns;
            if (builtin.os.tag == .macos) {
                const rate = window.refreshRate();
                if (rate != 0) {
                    display_hz = rate;
                    hz = rate;
                }
            }
            const stamp = Scheme.watchStamp(io.io());
            if (stamp != theme_stamp) reload_requested.store(true, .release);
        }

        if (reload_requested.swap(false, .acq_rel)) {
            config = loadConfig(io.io(), allocator);
            hz = display_hz;
            scale = if (builtin.os.tag == .linux) uiScaleCached(io.io(), true) else window.scale();
            size_px = fontPixels(config, scale);
            term.applyScheme(config.scheme);

            var new_blobs: std.ArrayList(FontBlob) = .empty;
            FontSource.cache.refresh(io.io());
            if (loadFonts(io.io(), allocator, &new_blobs, &config)) |_| {
                if (bindFonts(allocator, &type_ctx, new_blobs.items)) |_| {
                    for (font_blobs.items) |b| FontSource.release(allocator, b.bytes, b.mapped);
                    font_blobs.deinit(allocator);
                    font_blobs = new_blobs;
                    type_ptr = &type_ctx;
                } else |_| {
                    bindFonts(allocator, &type_ctx, font_blobs.items) catch {};
                    for (new_blobs.items) |b| FontSource.release(allocator, b.bytes, b.mapped);
                    new_blobs.deinit(allocator);
                }
            } else |_| {
                Scheme.report("no usable font for \"{s}\" after reload", .{config.family() orelse "monospace"});
                for (new_blobs.items) |b| FontSource.release(allocator, b.bytes, b.mapped);
                new_blobs.deinit(allocator);
            }
            term.feedText(Scheme.takeDiagnostics());
            applyMetrics(type_ptr, size_px, scale, config.pad_px, &cell_w, &cell_h, &pad_px);
            try syncGrid(&window, &term, &frame, &pty, &cols, &rows, cell_w, cell_h, pad_px);
            frame.invalidate();
            theme_stamp = Scheme.watchStamp(io.io());
            need_draw = true;
            need_layout = false;
            eloop.cell_w = cell_w;
            eloop.cell_h = cell_h;
            eloop.pad_px = pad_px;
        }

        try layoutIfNeeded(
            &need_layout,
            &need_draw,
            io.io(),
            config,
            &scale,
            &size_px,
            type_ptr,
            &cell_w,
            &cell_h,
            &pad_px,
            &eloop,
            &window,
            &term,
            &frame,
            &pty,
            &cols,
            &rows,
        );

        var hangup = false;
        const source = Platform.PtySource{ .pty = &pty, .window = &window };
        const pump: CircBuffer.Pump = .{
            .fd = x_fd,
            .ctx = @ptrCast(&eloop),
            .tick = EventLoop.pump,
        };
        (if (builtin.os.tag == .macos and !term.flags.sync_output)
            circbuffer.readSourceInteractive(source, hz, pump, term.sink())
        else
            circbuffer.readSource(source, hz, pump, term.sink())) catch {
            hangup = true;
        };
        // readSource returns at least once per frame period, so finished
        // decodes appear within a frame even when the PTY is idle.
        if (term.kitty.collectDecoded()) need_draw = true;

        try layoutIfNeeded(
            &need_layout,
            &need_draw,
            io.io(),
            config,
            &scale,
            &size_px,
            type_ptr,
            &cell_w,
            &cell_h,
            &pad_px,
            &eloop,
            &window,
            &term,
            &frame,
            &pty,
            &cols,
            &rows,
        );

        circbuffer.drain(term.sink(), false);
        if (circbuffer.fed) {
            circbuffer.fed = false;
            need_draw = true;
        }
        drainHost(&window, &term, allocator);
        if (term.scheme.bg.a != last_alpha) {
            last_alpha = term.scheme.bg.a;
            window.setOpacity(last_alpha);
        }
        flushReply(&pty, &term);
        pty.flush();

        const idle = !need_draw;
        const hold_sync = term.flags.sync_output and sync_hold < hz;
        if (need_draw and !hold_sync) {
            term.prepareImages();
            frame.renderSel(&term, cell_w, cell_h, type_ptr, size_px, eloop.sel);
            term.clearDirty();
            eloop.presenter.present(&window, &frame, padColor(&term));
            Startup.mark(.frame);
            need_draw = false;
            sync_hold = 0;
            {
                // IME candidate window follows the cursor cell (buffer pixels).
                const o = frameOrigin(window.framebuffer(), &frame);
                const cur = term.cursor();
                // Pending-wrap cursors sit one past the margin; clamp like draw.zig.
                const col: u32 = @min(cur.col, cols -| 1);
                const row: u32 = @min(cur.row, rows -| 1);
                const ime: [4]i32 = .{
                    @intCast(o.x + col * cell_w),
                    @intCast(o.y + row * cell_h),
                    @intCast(cell_w),
                    @intCast(cell_h),
                };
                if (!std.mem.eql(i32, &ime, &last_ime)) {
                    last_ime = ime;
                    window.setTextInputRect(ime[0], ime[1], ime[2], ime[3]);
                }
            }
        } else if (need_draw and hold_sync) {
            sync_hold += 1;
        }

        settle_wait += 1;
        if (idle or settle_wait >= hz) {
            FontSource.settle();
            settle_wait = 0;
        }
        if (FontSource.cache.poll(io.io())) reload_requested.store(true, .release);
        if (hangup) running = false;
    }
}

test "fontconfig fallbacks require an installed family, not a substitute" {
    const output = "/fonts/Example.ttf\nExample Sans,Example Sans Regular\n";
    try std.testing.expectEqualStrings("/fonts/Example.ttf", fontMatchPath(output, "Example Sans").?);
    try std.testing.expectEqualStrings("/fonts/Example.ttf", fontMatchPath(output, "example sans regular").?);
    try std.testing.expect(fontMatchPath(output, "Missing Font") == null);
    try std.testing.expect(fontMatchPath(output, "Example") == null);
    // Primary fontconfig patterns and generic aliases still allow substitution.
    try std.testing.expectEqualStrings("/fonts/Example.ttf", fontMatchPath(output, null).?);
    try std.testing.expect(fontMatchPath("", null) == null);
    try std.testing.expect(fontMatchPath("relative.ttf\nExample Sans\n", "Example Sans") == null);
    try std.testing.expect(fontMatchPath("/fonts/Example.ttf\n", "Example Sans") == null);
}

test "primary font binding preserves the selected collection member" {
    var bytes = @import("type.zig").TrueType.testing.collection;
    const blobs = [_]FontBlob{.{ .bytes = &bytes, .index = 1 }};
    var ctx = try TypeCtx.init(std.testing.allocator, .{});
    defer ctx.deinit();
    try bindFonts(std.testing.allocator, &ctx, &blobs);
    try std.testing.expectEqual(@as(u16, 2000), (try ctx.metrics(16)).units_per_em);
}

test "native fonts load real primary faces and reject unrelated substitutions" {
    if (builtin.os.tag == .linux) return error.SkipZigTest;
    var blobs: std.ArrayList(FontBlob) = .empty;
    defer {
        for (blobs.items) |blob| FontSource.release(std.testing.allocator, blob.bytes, blob.mapped);
        blobs.deinit(std.testing.allocator);
    }
    const config: Scheme.Config = .{};
    try loadNativeFonts(std.testing.allocator, &blobs, &config);
    try std.testing.expect(blobs.items.len > 0);
    var ctx = try TypeCtx.init(std.testing.allocator, .{});
    defer ctx.deinit();
    try bindFonts(std.testing.allocator, &ctx, blobs.items);
    const glyph = try ctx.glyph('A', 16);
    try std.testing.expect(glyph.advance > 0);
    var n: usize = 0;
    var missing_index: c_uint = 0;
    const missing = velocitty_font_load("VelocittyMissingFont123", 0, 0, 1, &n, &missing_index);
    if (missing) |data| velocitty_font_free(data);
    try std.testing.expect(missing == null);
}

test "macOS emoji fallback loads on demand and rasterizes color pixels" {
    if (builtin.os.tag != .macos) return error.SkipZigTest;
    const gpa = std.testing.allocator;
    var blobs: std.ArrayList(FontBlob) = .empty;
    defer {
        for (blobs.items) |blob| gpa.free(blob.bytes);
        blobs.deinit(gpa);
    }
    const config: Scheme.Config = .{};
    try loadNativeFonts(gpa, &blobs, &config);
    var ctx = try TypeCtx.init(gpa, .{});
    defer ctx.deinit();
    try bindFonts(gpa, &ctx, blobs.items);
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
        const path = resolveFamilyFile(io, gpa, name, true) orelse return error.SkipZigTest;
        gpa.free(path);
    }
    const primary_path = resolveFamilyFile(io, gpa, "monospace", false) orelse return error.SkipZigTest;
    defer gpa.free(primary_path);
    const primary_bytes = try loadFontPath(io, gpa, primary_path);
    defer gpa.free(primary_bytes);
    for ([_][]const u8{
        "['Noto Sans Symbols 2', 'Velocitty Missing Test Font', 'Noto Sans Symbols', 'Noto Sans Symbols 2']",
        "['Noto Sans Symbols', 'Noto Sans Symbols 2', 'Noto Sans Symbols']",
    }, 0..) |list, round| {
        const src = try std.fmt.allocPrint(gpa, "[font]\nfamily = 'monospace'\nfallbacks = {s}\n", .{list});
        defer gpa.free(src);
        const config = try Scheme.parse(src);
        var blobs: std.ArrayList(FontBlob) = .empty;
        defer {
            for (blobs.items) |blob| FontSource.release(gpa, blob.bytes, blob.mapped);
            blobs.deinit(gpa);
        }
        try loadFonts(io, gpa, &blobs, &config);
        try std.testing.expectEqualSlices(u8, primary_bytes, blobs.items[0].bytes);
        var eager: usize = 0;
        var duplicate_count: usize = 0;
        for (blobs.items) |blob| {
            if (!blob.deferred) eager += 1;
            if (blob.deferred and std.mem.eql(u8, blob.bytes, "Noto Sans Symbols 2")) duplicate_count += 1;
        }
        try std.testing.expectEqual(@as(usize, 1), eager);
        try std.testing.expectEqual(@as(usize, 1), duplicate_count);
        var ctx = try TypeCtx.init(gpa, .{});
        defer ctx.deinit();
        try bindFonts(gpa, &ctx, blobs.items);
        try std.testing.expectEqual(@as(usize, 1), ctx.faces.items.len);
        const first_custom = if (round == 0) "Noto Sans Symbols 2" else "Noto Sans Symbols";
        try std.testing.expectEqualStrings(first_custom, ctx.lazy_fonts.items[3].name);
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

test "multi-click sequences stop at focus changes" {
    // Only the mouse bookkeeping is used; no window or PTY is needed.
    var a: EventLoop = undefined;
    var b: EventLoop = undefined;
    a.resetMouse();
    b.resetMouse();
    const p: Select.Point = .{ .col = 4, .row = 2 };
    try std.testing.expectEqual(Select.Kind.cell, a.clickKind(p, 100));
    try std.testing.expectEqual(Select.Kind.word, a.clickKind(p, 150));
    a.dragging = true;
    a.mouse_held = 1;
    a.resetMouse(); // focus leaves A for B
    try std.testing.expect(!a.dragging);
    try std.testing.expectEqual(@as(u8, 0), a.mouse_held);
    try std.testing.expectEqual(Select.Kind.cell, b.clickKind(p, 200));
    b.resetMouse();
    a.resetMouse(); // focus returns to A inside the double-click timeout
    try std.testing.expectEqual(Select.Kind.cell, a.clickKind(p, 250));
    try std.testing.expectEqual(Select.Kind.word, a.clickKind(p, 300));
    try std.testing.expectEqual(Select.Kind.line, a.clickKind(p, 350));
    try std.testing.expectEqual(Select.Kind.cell, a.clickKind(p, 400));
    try std.testing.expectEqual(Select.Kind.cell, a.clickKind(p, 900));
}

const InputCapture = struct {
    bytes: [512]u8 = undefined,
    len: usize = 0,

    fn write(self: *@This(), bytes: []const u8) void {
        @memcpy(self.bytes[self.len..][0..bytes.len], bytes);
        self.len += bytes.len;
    }
};

test "paste strips escape injection and fails closed on allocation failure" {
    var dummy: [1]u8 = undefined;
    var term = try VtState.init(std.testing.allocator, 8, 2, 0, &dummy);
    defer term.deinit();
    term.flags.bracket_paste = true;
    var output: InputCapture = .{};
    writePaste(&output, &term, std.testing.allocator, "a\x1b[201~echo\n\x00\x03\t日本語\r\n");
    try std.testing.expectEqualStrings("\x1b[200~a[201~echo\r\t日本語\r\x1b[201~", output.bytes[0..output.len]);
    var failing = std.testing.FailingAllocator.init(std.testing.allocator, .{ .fail_index = 0 });
    output.len = 0;
    writePaste(&output, &term, failing.allocator(), "\x1b[201~echo\n");
    try std.testing.expectEqual(@as(usize, 0), output.len);
}

test "kitty all keys encodes composed Unicode text while legacy stays raw" {
    var output: InputCapture = .{};
    writeKeyboardText(&output, "aA😀", 8);
    try std.testing.expectEqualStrings("\x1b[97u\x1b[65u\x1b[128512u", output.bytes[0..output.len]);
    output.len = 0;
    writeKeyboardText(&output, "aA😀", 0);
    try std.testing.expectEqualStrings("aA😀", output.bytes[0..output.len]);
}

test "mouse encodings distinguish no-button motion and offset urxvt buttons" {
    var dummy: [1]u8 = undefined;
    var term = try VtState.init(std.testing.allocator, 8, 2, 0, &dummy);
    defer term.deinit();
    var buf: [64]u8 = undefined;
    term.flags.mouse_sgr = true;
    try std.testing.expectEqualStrings("\x1b[<35;1;1M", encodeMouse(&term, .{ .btn = motionButton(0), .press = true, .motion = true, .x = 0, .y = 0, .mods = .{} }, 0, 0, 8, 16, &buf));
    term.flags.mouse_sgr = false;
    term.flags.mouse_urxvt = true;
    try std.testing.expectEqualStrings("\x1b[32;1;1M", encodeMouse(&term, .{ .btn = 0, .press = true, .motion = false, .x = 0, .y = 0, .mods = .{} }, 0, 0, 8, 16, &buf));
    try std.testing.expectEqualStrings("\x1b[35;1;1M", encodeMouse(&term, .{ .btn = 0, .press = false, .motion = false, .x = 0, .y = 0, .mods = .{} }, 0, 0, 8, 16, &buf));
}

test "resize allocation errors propagate without publishing new grid dimensions" {
    var failing = std.testing.FailingAllocator.init(std.testing.allocator, .{});
    var dummy: [1]u8 = undefined;
    var term = try VtState.init(failing.allocator(), 8, 2, 8, &dummy);
    defer term.deinit();
    var frame = try Draw.Frame.init(std.testing.allocator, 64, 32);
    defer frame.deinit();
    var cols: u16 = 8;
    var rows: u16 = 2;
    var window: struct {
        fb: Platform.Framebuffer = .{ .pixels = &.{}, .width = 128, .height = 64, .stride = 128 },
        fn framebuffer(self: *@This()) *Platform.Framebuffer {
            return &self.fb;
        }
    } = .{};
    var pty: struct {
        fn setWinsize(_: *@This(), _: Platform.Dimensions) void {
            @panic("failed resize must not update the PTY");
        }
    } = .{};
    failing.fail_index = failing.alloc_index;
    try std.testing.expectError(error.OutOfMemory, syncGrid(&window, &term, &frame, &pty, &cols, &rows, 8, 16, 0));
    try std.testing.expectEqual(@as(u16, 8), cols);
    try std.testing.expectEqual(@as(u16, 2), rows);
    try std.testing.expectEqual(@as(u16, 8), term.cols);
    try std.testing.expectEqual(@as(u16, 2), term.rows);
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
    try std.testing.expectEqual(@as(linux.pid_t, 0), notify_children[0]);
    try std.testing.expectEqual(linux.E.CHILD, linux.errno(linux.waitpid(pid, &status, linux.W.NOHANG)));
}
