//! Window, clipboard, and PTY go through Peak (`godstack/Peak`). Peak picks
//! Wayland, then X11. This file maps Peak events onto the terminal's Event.

const std = @import("std");
const builtin = @import("builtin");
const peak = @import("peak.zig");
pub const CursorShape = peak.CursorShape;

pub const Dimensions = struct {
    cols: u16,
    rows: u16,
    px_w: u16 = 0,
    px_h: u16 = 0,
};

pub const Event = union(enum) {
    pub const KeyMod = packed struct {
        shift: bool = false,
        ctrl: bool = false,
        alt: bool = false,
        super: bool = false,
    };

    pub const KeyEvent = struct {
        key: KeyCode,
        mods: KeyMod,
        /// Unicode (unshifted when possible) for kitty / modifyOtherKeys.
        cp: u21 = 0,
    };

    pub const MouseWheel = struct {
        up: bool,
        x: i32,
        y: i32,
        mods: KeyMod,
        steps: u8 = 1,
    };

    pub const Button = enum { none, left, middle, right };

    pub const Mouse = struct {
        /// None for a move.
        button: Button = .none,
        x: i32 = 0,
        y: i32 = 0,
        mods: KeyMod = .{},
        time: u32 = 0,
    };

    pub const Clipboard = enum { clipboard, primary };

    pub const KeyCode = enum {
        enter,
        escape,
        backspace,
        tab,
        space,
        arrow_up,
        arrow_down,
        arrow_left,
        arrow_right,
        page_up,
        page_down,
        home,
        end,
        insert,
        delete,
        f1,
        f2,
        f3,
        f4,
        f5,
        f6,
        f7,
        f8,
        f9,
        f10,
        f11,
        f12,
        unknown,
    };

    key_press: KeyEvent,
    mouse_wheel: MouseWheel,
    mouse_down: Mouse,
    mouse_up: Mouse,
    mouse_move: Mouse,
    paste_request: Clipboard,
    copy_request,
    paste: []const u8,
    /// UTF-8 from the keyboard, after compose and dead keys (NUL-padded).
    text_input: [64]u8,
    /// The framebuffer changed size.
    resize,
    /// Window contents were lost (Expose) or need a full present.
    redraw,
    focus_gained,
    focus_lost,
    quit,
};

pub const Framebuffer = struct {
    pixels: []u32,
    width: u32,
    height: u32,
    stride: u32,
};

/// Child process to run in the PTY. Empty `argv` means `$SHELL` (or `/bin/sh`).
pub const Spawn = struct {
    argv: []const [*:0]const u8 = &.{},
    cwd: ?[*:0]const u8 = null,
    /// TERM and TERM_PROGRAM for the child.
    term: [:0]const u8,
    program: [:0]const u8,
};

pub const PtySource = struct {
    pty: *Pty,
    window: ?*Window = null,

    pub fn read(self: PtySource, dest: []u8) error{ Hangup, WouldBlock }!usize {
        return switch (peak.fdRead(self.pty.fd(), dest)) {
            .n => |n| n,
            .would_block => error.WouldBlock,
            .eof => error.Hangup,
        };
    }

    /// Until the PTY is readable, `timeout_ms` passes, or (with
    /// `window_events`) the window has events.
    pub fn wait(self: PtySource, window_events: bool, timeout_ms: c_int) void {
        const handles = [_]peak.Handle{self.pty.fd()};
        _ = peak.peak_wait(if (window_events and self.window != null) &self.window.?.win else null, &handles, 1, timeout_ms);
    }
};

/// The terminal's window (Peak picks Wayland, then X11; or the native one).
pub const Window = struct {
    win: peak.Window = undefined,
    fb: Framebuffer = .{ .pixels = &.{}, .width = 0, .height = 0, .stride = 0 },
    paste: []u8 = &.{},
    gpa: std.mem.Allocator = std.heap.page_allocator,

    pub fn open(allocator: std.mem.Allocator, title: [:0]const u8, class: [:0]const u8, width: u32, height: u32) !Window {
        if (!peak.init()) return error.CannotOpenDisplay;
        const win = peak.windowOpen(title, width, height, .{});
        if (!win.live()) {
            peak.quit();
            return error.CannotOpenDisplay;
        }
        var self: Window = .{ .win = win, .gpa = allocator };
        self.syncFb();
        if (class.len != 0) self.setClass(class);
        return self;
    }

    /// The buffer `present` shows (resized with the window).
    pub fn framebuffer(self: *Window) *Framebuffer {
        return &self.fb;
    }

    pub fn scale(self: *Window) f32 {
        return self.win.scale();
    }

    /// 0 when unknown (only macOS reports it).
    pub fn refreshRate(self: *Window) u32 {
        return self.win.refreshRate();
    }

    pub fn close(self: *Window) void {
        if (self.paste.len != 0) self.gpa.free(self.paste);
        self.paste = &.{};
        self.win.close();
        peak.quit();
    }

    pub fn present(self: *Window) void {
        self.win.present();
    }

    /// Present only framebuffer rows [y, y+h); the rest of the last present stays.
    pub fn presentRect(self: *Window, y: u32, h: u32) void {
        self.win.presentRect(y, h);
    }

    /// Display connection fd. Poll with the PTY; do not read it.
    pub fn eventFd(self: *Window) c_int {
        return self.win.fd();
    }

    pub fn setTitle(self: *Window, title: [:0]const u8) void {
        self.win.setTitle(title);
    }

    pub fn setTextInputRect(self: *Window, x: i32, y: i32, w: i32, h: i32) void {
        self.win.setTextInputRect(x, y, w, h);
    }

    pub fn setClass(self: *Window, class: [:0]const u8) void {
        self.win.setClass(class);
    }

    pub fn setOpacity(self: *Window, alpha: u8) void {
        self.win.setOpacity(alpha);
    }

    pub fn setPointer(self: *Window, shape: CursorShape) void {
        self.win.setCursorShape(shape);
    }

    pub fn setClipboard(self: *Window, text: []const u8) void {
        _ = peak.clipSet(&self.win, .clipboard, text);
    }

    pub fn setPrimary(self: *Window, text: []const u8) void {
        _ = peak.clipSet(&self.win, .primary, text);
    }

    pub fn requestPasteFrom(self: *Window, src: Event.Clipboard) void {
        _ = peak.clipRequest(&self.win, switch (src) {
            .clipboard => .clipboard,
            .primary => .primary,
        });
    }

    pub fn pollEvent(self: *Window, ev: *Event) bool {
        while (self.win.epoll()) |raw| {
            switch (raw) {
                .none, .last, .pointer_connected, .pointer_disconnected, .drop => continue,
                .window_close => {
                    ev.* = .quit;
                    return true;
                },
                .window_resize => {
                    self.syncFb();
                    ev.* = .resize;
                    return true;
                },
                .expose => {
                    ev.* = .redraw;
                    return true;
                },
                .focus => |on| {
                    ev.* = if (on) .focus_gained else .focus_lost;
                    return true;
                },
                .key_down => |k| {
                    if (isPaste(k)) {
                        ev.* = .{ .paste_request = .clipboard };
                        return true;
                    }
                    if (isCopy(k)) {
                        ev.* = .copy_request;
                        return true;
                    }
                    if (specialKey(k.key)) |key| {
                        ev.* = .{ .key_press = .{ .key = key, .mods = modsOf(k.mod) } };
                        return true;
                    }
                    // macOS: Option composes characters, which arrive as text.
                    if (builtin.os.tag == .macos and k.mod.alt and !k.mod.ctrl and !k.mod.super) continue;
                    if (k.mod.ctrl or k.mod.alt or k.mod.super) {
                        // Peak's code is the layout-produced byte, including
                        // C0 bytes for Control punctuation. Multibyte compose
                        // remains on the text path.
                        if ((k.code > 0 and k.code < 128) or (k.mod.ctrl and k.key == .space)) {
                            const cp: u21 = @intCast(if (k.code == 0) 32 else if (k.code < 32 and k.mod.ctrl) k.code + 64 else k.code);
                            ev.* = .{ .key_press = .{ .key = if (k.key == .space) .space else .unknown, .mods = modsOf(k.mod), .cp = cp } };
                            return true;
                        }
                        continue;
                    }
                    // Printable keys arrive as PEAK_EVENT_TEXT. Swallow the key.
                    continue;
                },
                .key_up => continue,
                .text => {
                    var text: [64]u8 = @splat(0);
                    const n = peak.textTake(&self.win, &text) orelse continue;
                    if (n < text.len) text[n] = 0;
                    ev.* = .{ .text_input = text };
                    return true;
                },
                .clip => {
                    const n = peak.clipTake(&self.win, self.pasteBuffer()) orelse continue;
                    ev.* = .{ .paste = self.paste[0..n] };
                    return true;
                },
                .pointer => |p| {
                    const x: i32 = @intFromFloat(p.x);
                    const y: i32 = @intFromFloat(p.y);
                    const m = modsOf(p.mod);
                    switch (p.kind) {
                        .wheel_up, .wheel_down => {
                            if (p.state != .pressed) continue;
                            ev.* = .{ .mouse_wheel = .{
                                .up = p.kind == .wheel_up,
                                .x = x,
                                .y = y,
                                .mods = m,
                            } };
                            return true;
                        },
                        .left, .right, .middle, .touch => {
                            const button: Event.Button = switch (p.kind) {
                                .right => .right,
                                .middle => .middle,
                                else => .left,
                            };
                            const mouse = Event.Mouse{
                                .button = button,
                                .x = x,
                                .y = y,
                                .mods = m,
                                .time = nowMs(),
                            };
                            switch (p.state) {
                                .pressed => ev.* = .{ .mouse_down = mouse },
                                .released => ev.* = .{ .mouse_up = mouse },
                                .moved => {
                                    var move = mouse;
                                    move.button = .none;
                                    ev.* = .{ .mouse_move = move };
                                },
                            }
                            return true;
                        },
                    }
                },
            }
        }
        return false;
    }

    fn syncFb(self: *Window) void {
        const px = self.win.backbuffer();
        self.fb = .{
            .pixels = px,
            .width = self.win.width,
            .height = self.win.height,
            .stride = self.win.width,
        };
    }

    /// Where pastes land (1 MiB), allocated at the first one.
    fn pasteBuffer(self: *Window) []u8 {
        if (self.paste.len == 0) self.paste = self.gpa.alloc(u8, 1 << 20) catch return &.{};
        return self.paste;
    }
};

/// The child's pseudo-terminal. Writes queue and are flushed as the child
/// reads them, in order.
pub const Pty = struct {
    proc: peak.Proc = .{ .fd = peak.handle_invalid, .pid = 0 },
    pending: std.ArrayList(u8) = .empty,
    pending_offset: usize = 0,

    pub fn open(dims: Dimensions, spawn: Spawn) !Pty {
        var self: Pty = .{};
        var argv_buf: [65]?[*:0]const u8 = undefined;
        const file: [*:0]const u8 = if (spawn.argv.len == 0) blk: {
            const shell = shellPath();
            argv_buf[0] = shell;
            argv_buf[1] = null;
            break :blk shell;
        } else blk: {
            if (spawn.argv.len >= argv_buf.len) return error.OpenPty;
            for (spawn.argv, 0..) |arg, i| argv_buf[i] = arg;
            argv_buf[spawn.argv.len] = null;
            break :blk spawn.argv[0];
        };

        var cwd_buf: [4096]u8 = undefined;
        const have_back = spawn.cwd != null and peak.peak_filesystem_cwd(&cwd_buf, cwd_buf.len) != 0;
        if (spawn.cwd != null and !have_back) return error.OpenPty;
        if (spawn.cwd) |dir| {
            if (peak.peak_filesystem_chdir(dir) == 0) return error.OpenPty;
        }
        defer if (have_back) {
            _ = peak.peak_filesystem_chdir(@ptrCast(&cwd_buf));
        };

        pushChildEnv(dims, spawn);
        defer popChildEnv();

        self.proc = peak.ptySpawn(std.mem.span(file), @ptrCast(&argv_buf), dims.cols, dims.rows, dims.px_w, dims.px_h) orelse return error.OpenPty;
        return self;
    }

    pub fn close(self: *Pty) void {
        peak.ptyClose(&self.proc);
        self.pending.deinit(std.heap.page_allocator);
    }

    pub fn fd(self: *const Pty) peak.Handle {
        return self.proc.fd;
    }

    pub fn write(self: *Pty, bytes: []const u8) void {
        if (bytes.len == 0) return;
        // Compact consumed bytes before appending, preserving the order of all
        // keyboard, paste, and terminal reply writes across short writes.
        if (self.pending_offset != 0) {
            const remaining = self.pending.items.len - self.pending_offset;
            std.mem.copyForwards(u8, self.pending.items[0..remaining], self.pending.items[self.pending_offset..]);
            self.pending.items.len = remaining;
            self.pending_offset = 0;
        }
        self.pending.appendSlice(std.heap.page_allocator, bytes) catch @panic("PTY input queue allocation failed");
        self.flush();
    }

    pub fn flush(self: *Pty) void {
        while (self.pending_offset < self.pending.items.len) {
            switch (peak.fdWrite(self.proc.fd, self.pending.items[self.pending_offset..])) {
                .n => |n| {
                    if (n == 0) return;
                    self.pending_offset += n;
                },
                .would_block => return,
                .eof => {
                    self.pending.clearRetainingCapacity();
                    self.pending_offset = 0;
                    return;
                },
            }
        }
        self.pending.clearRetainingCapacity();
        self.pending_offset = 0;
    }

    pub fn setWinsize(self: *Pty, dims: Dimensions) void {
        peak.ptyResize(&self.proc, dims.cols, dims.rows, dims.px_w, dims.px_h);
        if (builtin.os.tag != .linux) return;
        var pgrp: std.os.linux.pid_t = 0;
        if (std.os.linux.tcgetpgrp(self.proc.fd, &pgrp) == 0 and pgrp > 1) {
            _ = std.os.linux.kill(-pgrp, std.os.linux.SIG.WINCH);
        } else if (self.proc.pid > 1) {
            _ = std.os.linux.kill(self.proc.pid, std.os.linux.SIG.WINCH);
        }
    }
};

fn modsOf(m: peak.KeyMod) Event.KeyMod {
    return .{
        .shift = m.shift,
        .ctrl = m.ctrl,
        .alt = m.alt,
        .super = m.super,
    };
}

fn isCopy(k: peak.Key) bool {
    if (builtin.os.tag == .macos and k.mod.super and !k.mod.ctrl and !k.mod.alt and k.key == .c) return true;
    return k.mod.ctrl and k.mod.shift and !k.mod.alt and k.key == .c;
}

fn isPaste(k: peak.Key) bool {
    if (builtin.os.tag == .macos and k.mod.super and !k.mod.ctrl and !k.mod.alt and k.key == .v) return true;
    if (k.mod.shift and !k.mod.ctrl and !k.mod.alt and k.key == .insert) return true;
    return k.mod.ctrl and k.mod.shift and !k.mod.alt and k.key == .v;
}

fn specialKey(key: peak.KeyCode) ?Event.KeyCode {
    return switch (key) {
        .enter => .enter,
        .escape => .escape,
        .backspace => .backspace,
        .tab => .tab,
        .up => .arrow_up,
        .down => .arrow_down,
        .left => .arrow_left,
        .right => .arrow_right,
        .page_up => .page_up,
        .page_down => .page_down,
        .home => .home,
        .end => .end,
        .insert => .insert,
        .delete => .delete,
        .f1 => .f1,
        .f2 => .f2,
        .f3 => .f3,
        .f4 => .f4,
        .f5 => .f5,
        .f6 => .f6,
        .f7 => .f7,
        .f8 => .f8,
        .f9 => .f9,
        .f10 => .f10,
        .f11 => .f11,
        .f12 => .f12,
        else => null,
    };
}

fn nowMs() u32 {
    return @truncate(peak.time() / 1_000_000);
}

var shell_buf: [4096]u8 = undefined;
fn shellPath() [*:0]const u8 {
    const key = if (builtin.os.tag == .windows) "COMSPEC" else "SHELL";
    if (peak.peak_env_get(key, &shell_buf, shell_buf.len) != 0) return @ptrCast(&shell_buf);
    return if (builtin.os.tag == .windows) "cmd.exe" else "/bin/sh";
}

const Saved = struct {
    name: [:0]const u8 = "",
    had: bool = false,
    /// Values that do not fit are lost: the variable is unset on restore.
    /// Peak reads an empty value as unset, so an empty one is lost too.
    buf: [4096]u8 = undefined,
    n: usize = 0,
};

/// Our own values of the variables `pushChildEnv` set, restored by `popChildEnv`.
var saved_env: [8]Saved = undefined;
var saved_len: usize = 0;

/// Set what the child's environment says about its terminal in our own
/// environment (the child inherits it); `popChildEnv` restores it.
fn pushChildEnv(dims: Dimensions, spawn: Spawn) void {
    var id_buf: [32]u8 = undefined;
    var col_buf: [16]u8 = undefined;
    var row_buf: [16]u8 = undefined;
    const vars = [_]struct { name: [:0]const u8, value: ?[*:0]const u8 }{
        .{ .name = "TERM", .value = spawn.term },
        .{ .name = "COLORTERM", .value = "truecolor" },
        .{ .name = "TERM_PROGRAM", .value = spawn.program },
        .{ .name = "KITTY_WINDOW_ID", .value = std.mem.printSentinel(&id_buf, "{d}", .{peak.pid()}, 0) catch "1" },
        .{ .name = "KITTY_LISTEN_ON", .value = null },
        .{ .name = "COLUMNS", .value = std.mem.printSentinel(&col_buf, "{d}", .{dims.cols}, 0) catch "80" },
        .{ .name = "LINES", .value = std.mem.printSentinel(&row_buf, "{d}", .{dims.rows}, 0) catch "24" },
    };
    comptime std.debug.assert(vars.len <= saved_env.len);
    for (vars, saved_env[0..vars.len]) |v, *slot| {
        slot.* = .{ .name = v.name };
        if (peak.peak_env_get(v.name, &slot.buf, slot.buf.len) != 0) {
            if (std.mem.indexOfScalar(u8, &slot.buf, 0)) |n| {
                slot.had = true;
                slot.n = n;
            }
        }
        _ = peak.peak_env_set(v.name, v.value);
    }
    saved_len = vars.len;
}

fn popChildEnv() void {
    for (saved_env[0..saved_len]) |*slot| {
        if (!slot.had) {
            _ = peak.peak_env_set(slot.name, null);
            continue;
        }
        slot.buf[slot.n] = 0;
        _ = peak.peak_env_set(slot.name, slot.buf[0..slot.n :0]);
    }
    saved_len = 0;
}
