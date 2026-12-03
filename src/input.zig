//! What the keyboard, mouse and clipboard send to the application, encoded
//! for the terminal's current modes: xterm keys and modifiers,
//! modifyOtherKeys, the kitty keyboard protocol, mouse reports and
//! bracketed paste.

const std = @import("std");
const Platform = @import("platform/platform.zig");
const VtState = @import("vt.zig").VtState;

const KeyCode = Platform.Event.KeyCode;
const KeyMod = Platform.Event.KeyMod;

const KittyKeys = @import("vt.zig").KittyKeys;

/// The terminal state input encoding depends on.
pub const Modes = struct {
    app_cursor: bool = false,
    /// Kitty keyboard protocol flags.
    kitty: u16 = 0,
    modify_other_keys: u8 = VtState.default_modify_other_keys,
    bracket_paste: bool = false,
    mouse_sgr: bool = false,
    mouse_pixels: bool = false,
    mouse_urxvt: bool = false,
    /// The grid's size in cells, which mouse reports are clamped to.
    cols: u16 = 80,
    rows: u16 = 24,

    pub fn of(term: *const VtState) Modes {
        return .{
            .app_cursor = term.flags.app_cursor,
            .kitty = term.kittyKeyboard(),
            .modify_other_keys = term.modify_other_keys,
            .bracket_paste = term.flags.bracket_paste,
            .mouse_sgr = term.flags.mouse_sgr,
            .mouse_pixels = term.flags.mouse_pixels,
            .mouse_urxvt = term.flags.mouse_urxvt,
            .cols = term.cols,
            .rows = term.rows,
        };
    }
};

pub fn key(code: KeyCode, mods: KeyMod, modes: Modes, cp: u21, buf: *[64]u8) []const u8 {
    const m = modNumber(mods);
    if (useKitty(code, m, modes.kitty)) return encodeKitty(code, m, cp, buf);
    return encodeLegacy(code, mods, m, modes.app_cursor, modes.modify_other_keys, cp, buf);
}

/// Typed text (after compose and dead keys): as is, or with kitty "report
/// all keys" one `CSI cp u` per code point. `out.write(bytes)` receives it.
pub fn text(out: anytype, bytes: []const u8, modes: Modes) void {
    if (modes.kitty & KittyKeys.all_keys == 0) {
        out.write(bytes);
        return;
    }
    var i: usize = 0;
    while (i < bytes.len) {
        const cp: u21 = if (bytes[i] < 0x80) blk: {
            const ascii = bytes[i];
            i += 1;
            break :blk ascii;
        } else @import("simd.zig").decodeUtf8Step(bytes, &i) orelse continue;
        var buf: [64]u8 = undefined;
        out.write(std.fmt.bufPrint(&buf, "\x1b[{d}u", .{cp}) catch unreachable);
    }
}

fn modNumber(mods: KeyMod) u8 {
    var m: u8 = 1;
    if (mods.shift) m += 1;
    if (mods.alt) m += 2;
    if (mods.ctrl) m += 4;
    if (mods.super) m += 8;
    return m;
}

fn useKitty(code: KeyCode, mod: u8, kitty: u16) bool {
    if (kitty == 0) return false;
    if (kitty & KittyKeys.all_keys != 0) return true;
    if (kitty & KittyKeys.disambiguate != 0) {
        if (code == .escape) return true;
        if (mod > 1) return true;
    }
    return false;
}

const KittyKey = struct { n: u16, final: u8 };

fn kittyKey(code: KeyCode, cp: u21) ?KittyKey {
    return switch (code) {
        .escape => .{ .n = 27, .final = 'u' },
        .enter => .{ .n = 13, .final = 'u' },
        .tab => .{ .n = 9, .final = 'u' },
        .backspace => .{ .n = 127, .final = 'u' },
        .space => .{ .n = 32, .final = 'u' },
        .insert => .{ .n = 2, .final = '~' },
        .delete => .{ .n = 3, .final = '~' },
        .page_up => .{ .n = 5, .final = '~' },
        .page_down => .{ .n = 6, .final = '~' },
        .home => .{ .n = 1, .final = 'H' },
        .end => .{ .n = 1, .final = 'F' },
        .arrow_up => .{ .n = 1, .final = 'A' },
        .arrow_down => .{ .n = 1, .final = 'B' },
        .arrow_right => .{ .n = 1, .final = 'C' },
        .arrow_left => .{ .n = 1, .final = 'D' },
        .f1 => .{ .n = 1, .final = 'P' },
        .f2 => .{ .n = 1, .final = 'Q' },
        .f3 => .{ .n = 1, .final = 'R' },
        .f4 => .{ .n = 1, .final = 'S' },
        .f5 => .{ .n = 15, .final = '~' },
        .f6 => .{ .n = 17, .final = '~' },
        .f7 => .{ .n = 18, .final = '~' },
        .f8 => .{ .n = 19, .final = '~' },
        .f9 => .{ .n = 20, .final = '~' },
        .f10 => .{ .n = 21, .final = '~' },
        .f11 => .{ .n = 23, .final = '~' },
        .f12 => .{ .n = 24, .final = '~' },
        else => blk: {
            const n = unicodeOf(cp) orelse break :blk null;
            if (n == 0 or n > 0xffff) break :blk null;
            break :blk .{ .n = @intCast(n), .final = 'u' };
        },
    };
}

/// Press events only: see `KittyKeys.supported`.
fn encodeKitty(code: KeyCode, mod: u8, cp: u21, buf: *[64]u8) []const u8 {
    const info = kittyKey(code, cp) orelse return "";
    return writeCsi(buf, info.n, mod, info.final);
}

fn writeCsi(buf: *[64]u8, n: u16, mod: u8, final: u8) []const u8 {
    if (mod > 1) {
        if (n == 1 and final != 'u' and final != '~') {
            return std.fmt.bufPrint(buf, "\x1b[1;{d}{c}", .{ mod, final }) catch "";
        }
        return std.fmt.bufPrint(buf, "\x1b[{d};{d}{c}", .{ n, mod, final }) catch "";
    }
    if (final == 'u' or final == '~') {
        return std.fmt.bufPrint(buf, "\x1b[{d}{c}", .{ n, final }) catch "";
    }
    return std.fmt.bufPrint(buf, "\x1b[{c}", .{final}) catch "";
}

fn encodeLegacy(
    code: KeyCode,
    mods: KeyMod,
    m: u8,
    app_cursor: bool,
    modify_other_keys: u8,
    cp: u21,
    buf: *[64]u8,
) []const u8 {
    const any = m > 1;
    switch (code) {
        .enter => {
            if (!any) return "\r";
            if (onlyAlt(mods)) return escPrefix("\r", buf);
            if (modify_other_keys >= 1) return mok(13, m, buf);
            return "\r";
        },
        .tab => {
            if (!any) return "\t";
            if (mods.shift and m == 2) return "\x1b[Z";
            if (modify_other_keys >= 1) return mok(9, m, buf);
            if (mods.shift) return "\x1b[Z";
            return "\t";
        },
        .escape => {
            if (!any) return "\x1b";
            if (modify_other_keys >= 1) return mok(27, m, buf);
            return "\x1b";
        },
        .backspace => {
            if (mods.ctrl and !mods.alt and !mods.super) return "\x08";
            if (onlyAlt(mods)) return "\x1b\x7f";
            if (m == 2 and modify_other_keys < 2) return "\x7f";
            if (any and modify_other_keys >= 1) return mok(127, m, buf);
            return "\x7f";
        },
        .space => {
            if (!any) return " ";
            if (mods.ctrl and !mods.alt and !mods.super) {
                buf[0] = 0;
                return buf[0..1];
            }
            if (onlyAlt(mods)) return escPrefix(" ", buf);
            if (modify_other_keys >= 1) return mok(32, m, buf);
            return " ";
        },
        .arrow_up => return cursor('A', m, app_cursor, buf),
        .arrow_down => return cursor('B', m, app_cursor, buf),
        .arrow_right => return cursor('C', m, app_cursor, buf),
        .arrow_left => return cursor('D', m, app_cursor, buf),
        .home => return cursor('H', m, app_cursor, buf),
        .end => return cursor('F', m, app_cursor, buf),
        .insert => return tilde(2, m, buf),
        .delete => return tilde(3, m, buf),
        .page_up => return tilde(5, m, buf),
        .page_down => return tilde(6, m, buf),
        .f1 => return fkeySS3('P', m, buf),
        .f2 => return fkeySS3('Q', m, buf),
        .f3 => return fkeySS3('R', m, buf),
        .f4 => return fkeySS3('S', m, buf),
        .f5 => return tilde(15, m, buf),
        .f6 => return tilde(17, m, buf),
        .f7 => return tilde(18, m, buf),
        .f8 => return tilde(19, m, buf),
        .f9 => return tilde(20, m, buf),
        .f10 => return tilde(21, m, buf),
        .f11 => return tilde(23, m, buf),
        .f12 => return tilde(24, m, buf),
        else => return encodeChar(mods, m, modify_other_keys, cp, buf),
    }
}

fn onlyAlt(mods: KeyMod) bool {
    return mods.alt and !mods.ctrl and !mods.super and !mods.shift;
}

fn cursor(final: u8, m: u8, app_cursor: bool, buf: *[64]u8) []const u8 {
    if (m > 1) return std.fmt.bufPrint(buf, "\x1b[1;{d}{c}", .{ m, final }) catch "";
    if (app_cursor) {
        buf[0] = 0x1b;
        buf[1] = 'O';
        buf[2] = final;
        return buf[0..3];
    }
    buf[0] = 0x1b;
    buf[1] = '[';
    buf[2] = final;
    return buf[0..3];
}

fn tilde(n: u16, m: u8, buf: *[64]u8) []const u8 {
    if (m > 1) return std.fmt.bufPrint(buf, "\x1b[{d};{d}~", .{ n, m }) catch "";
    return std.fmt.bufPrint(buf, "\x1b[{d}~", .{n}) catch "";
}

fn fkeySS3(final: u8, m: u8, buf: *[64]u8) []const u8 {
    if (m > 1) return std.fmt.bufPrint(buf, "\x1b[1;{d}{c}", .{ m, final }) catch "";
    buf[0] = 0x1b;
    buf[1] = 'O';
    buf[2] = final;
    return buf[0..3];
}

fn mok(code: u16, m: u8, buf: *[64]u8) []const u8 {
    return std.fmt.bufPrint(buf, "\x1b[27;{d};{d}~", .{ m, code }) catch "";
}

fn escPrefix(s: []const u8, buf: *[64]u8) []const u8 {
    if (s.len == 0 or 1 + s.len > buf.len) return s;
    buf[0] = 0x1b;
    @memcpy(buf[1 .. 1 + s.len], s);
    return buf[0 .. 1 + s.len];
}

/// The code point a key types, lowercased: chords carry it (`cp`), named
/// keys type none.
fn unicodeOf(cp: u21) ?u21 {
    if (cp == 0) return null;
    if (cp >= 'A' and cp <= 'Z') return cp + 32;
    return cp;
}

fn encodeChar(
    mods: KeyMod,
    m: u8,
    modify_other_keys: u8,
    cp: u21,
    buf: *[64]u8,
) []const u8 {
    const n21 = unicodeOf(cp) orelse return "";
    const n16: u16 = @intCast(@min(n21, 0xffff));
    if (n21 > 0xff) {
        if (m > 1 and modify_other_keys >= 1) return mok(n16, m, buf);
        return "";
    }
    var c: u8 = @intCast(n21);
    if (mods.shift and c >= 'a' and c <= 'z') c -= 32;

    const ctrl = mods.ctrl;
    const alt = mods.alt;
    const super = mods.super;

    if (super and modify_other_keys >= 1) return mok(n16, m, buf);
    if (ctrl and alt and modify_other_keys >= 1) return mok(n16, m, buf);

    if (ctrl and !alt and !super) {
        if (c == ' ') {
            buf[0] = 0;
            return buf[0..1];
        }
        if (c == '?') {
            buf[0] = 0x7f;
            return buf[0..1];
        }
        if (modify_other_keys >= 2) return mok(n16, m, buf);
        if ((c >= '@' and c <= '_') or (c >= 'a' and c <= 'z')) {
            buf[0] = c & 0x1f;
            return buf[0..1];
        }
        if (modify_other_keys >= 1) return mok(n16, m, buf);
        return "";
    }

    if (alt and !ctrl and !super) {
        buf[0] = 0x1b;
        buf[1] = c;
        return buf[0..2];
    }

    if (m > 1 and modify_other_keys >= 1) return mok(n16, m, buf);

    buf[0] = c;
    return buf[0..1];
}

fn enc(code: KeyCode, mods: KeyMod, kitty: u16, mok_mode: u8, cp: u21, buf: *[64]u8) []const u8 {
    return key(code, mods, .{ .kitty = kitty, .modify_other_keys = mok_mode }, cp, buf);
}

fn mouseCell(px: i32, cell: u32, max_cells: u16) u16 {
    if (cell == 0 or px < 0) return 1;
    const c = @as(u32, @intCast(px)) / cell + 1;
    return @intCast(@min(c, @as(u32, max_cells)));
}

/// What a mouse report is about: a button (pressed, released, or held
/// while moving), a move with none held, or a wheel step.
pub const Button = enum {
    left,
    middle,
    right,
    none,
    wheel_up,
    wheel_down,

    pub fn of(b: Platform.Event.Button) Button {
        return switch (b) {
            inline else => |t| @field(Button, @tagName(t)),
        };
    }

    /// The xterm button code.
    fn code(b: Button) u16 {
        return switch (b) {
            .left => 0,
            .middle => 1,
            .right => 2,
            .none => 3,
            .wheel_up => 64,
            .wheel_down => 65,
        };
    }
};

pub const MouseReport = struct {
    button: Button,
    press: bool,
    motion: bool,
    x: i32,
    y: i32,
    mods: KeyMod,
};

/// A mouse event for the terminal's reporting mode; `ox`/`oy` is the
/// grid's origin in window pixels.
pub fn mouse(
    modes: Modes,
    r: MouseReport,
    ox: u32,
    oy: u32,
    cell_w: u32,
    cell_h: u32,
    buf: *[64]u8,
) []const u8 {
    var btn = r.button.code();
    if (r.mods.shift) btn += 4;
    if (r.mods.alt) btn += 8;
    if (r.mods.ctrl) btn += 16;
    if (r.motion) btn += 32;

    const rel_x = r.x - @as(i32, @intCast(ox));
    const rel_y = r.y - @as(i32, @intCast(oy));
    const final: u8 = if (modes.mouse_sgr or modes.mouse_pixels) (if (r.press or r.motion) 'M' else 'm') else 'M';

    if (modes.mouse_pixels) {
        const x: u32 = @intCast(@max(1, rel_x + 1));
        const y: u32 = @intCast(@max(1, rel_y + 1));
        return std.fmt.bufPrint(buf, "\x1b[<{d};{d};{d}{c}", .{ btn, x, y, final }) catch "";
    }

    const col = mouseCell(rel_x, cell_w, modes.cols);
    const row = mouseCell(rel_y, cell_h, modes.rows);
    if (modes.mouse_sgr) {
        return std.fmt.bufPrint(buf, "\x1b[<{d};{d};{d}{c}", .{ btn, col, row, final }) catch "";
    }
    if (modes.mouse_urxvt) {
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

/// Pasted text, stripped of control bytes that could inject input, with
/// newlines as CR, bracketed when the application asked.
pub fn paste(pty: anytype, modes: Modes, allocator: std.mem.Allocator, raw: []const u8) void {
    // Never fall back to unfiltered input on allocation failure.
    const buf = allocator.alloc(u8, raw.len) catch return;
    defer allocator.free(buf);
    const n = sanitizePaste(buf, raw);
    if (modes.bracket_paste) pty.write("\x1b[200~");
    if (n != 0) pty.write(buf[0..n]);
    if (modes.bracket_paste) pty.write("\x1b[201~");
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

test "shift+tab is CSI Z" {
    var buf: [64]u8 = undefined;
    try std.testing.expectEqualStrings("\x1b[Z", enc(.tab, .{ .shift = true }, 0, 1, 0, &buf));
    try std.testing.expectEqualStrings("\t", enc(.tab, .{}, 0, 1, 0, &buf));
}

test "shift+tab kitty disambiguate" {
    var buf: [64]u8 = undefined;
    try std.testing.expectEqualStrings("\x1b[9;2u", enc(.tab, .{ .shift = true }, 1, 1, 0, &buf));
}

test "shift+enter" {
    var buf: [64]u8 = undefined;
    try std.testing.expectEqualStrings("\x1b[27;2;13~", enc(.enter, .{ .shift = true }, 0, 1, 0, &buf));
    try std.testing.expectEqualStrings("\x1b[13;2u", enc(.enter, .{ .shift = true }, 1, 1, 0, &buf));
    try std.testing.expectEqualStrings("\r", enc(.enter, .{}, 0, 1, 0, &buf));
}

test "ctrl punctuation uses modifyOtherKeys" {
    var buf: [64]u8 = undefined;
    try std.testing.expectEqualStrings("\x1b[27;5;46~", enc(.unknown, .{ .ctrl = true }, 0, 1, '.', &buf));
    try std.testing.expectEqualStrings("\x1b[46;5u", enc(.unknown, .{ .ctrl = true }, 1, 1, '.', &buf));
}

test "ctrl letter stays C0 without kitty" {
    var buf: [64]u8 = undefined;
    try std.testing.expectEqualStrings("\x01", enc(.unknown, .{ .ctrl = true }, 0, 1, 'a', &buf));
    try std.testing.expectEqualStrings("\x1b[97;5u", enc(.unknown, .{ .ctrl = true }, 1, 1, 'a', &buf));
}

test "alt letter is ESC prefix" {
    var buf: [64]u8 = undefined;
    try std.testing.expectEqualStrings("\x1ba", enc(.unknown, .{ .alt = true }, 0, 1, 'a', &buf));
}

test "modified arrows" {
    var buf: [64]u8 = undefined;
    try std.testing.expectEqualStrings("\x1b[A", enc(.arrow_up, .{}, 0, 1, 0, &buf));
    try std.testing.expectEqualStrings("\x1b[1;5A", enc(.arrow_up, .{ .ctrl = true }, 0, 1, 0, &buf));
    try std.testing.expectEqualStrings("\x1b[1;2A", enc(.arrow_up, .{ .shift = true }, 0, 1, 0, &buf));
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
    var output: InputCapture = .{};
    paste(&output, .{ .bracket_paste = true }, std.testing.allocator, "a\x1b[201~echo\n\x00\x03\t日本語\r\n");
    try std.testing.expectEqualStrings("\x1b[200~a[201~echo\r\t日本語\r\x1b[201~", output.bytes[0..output.len]);
    var failing = std.testing.FailingAllocator.init(std.testing.allocator, .{ .fail_index = 0 });
    output.len = 0;
    paste(&output, .{ .bracket_paste = true }, failing.allocator(), "\x1b[201~echo\n");
    try std.testing.expectEqual(@as(usize, 0), output.len);
}

test "kitty all keys encodes composed Unicode text while legacy stays raw" {
    var output: InputCapture = .{};
    text(&output, "aA😀", .{ .kitty = 8 });
    try std.testing.expectEqualStrings("\x1b[97u\x1b[65u\x1b[128512u", output.bytes[0..output.len]);
    output.len = 0;
    text(&output, "aA😀", .{});
    try std.testing.expectEqualStrings("aA😀", output.bytes[0..output.len]);
}

test "mouse encodings distinguish no-button motion and offset urxvt buttons" {
    var buf: [64]u8 = undefined;
    try std.testing.expectEqualStrings("\x1b[<35;1;1M", mouse(.{ .mouse_sgr = true, .cols = 8, .rows = 2 }, .{ .button = .none, .press = true, .motion = true, .x = 0, .y = 0, .mods = .{} }, 0, 0, 8, 16, &buf));
    const urxvt: Modes = .{ .mouse_urxvt = true, .cols = 8, .rows = 2 };
    try std.testing.expectEqualStrings("\x1b[32;1;1M", mouse(urxvt, .{ .button = .left, .press = true, .motion = false, .x = 0, .y = 0, .mods = .{} }, 0, 0, 8, 16, &buf));
    try std.testing.expectEqualStrings("\x1b[35;1;1M", mouse(urxvt, .{ .button = .left, .press = false, .motion = false, .x = 0, .y = 0, .mods = .{} }, 0, 0, 8, 16, &buf));
}

test "shift+backspace sends DEL unless modifyOtherKeys is 2" {
    var buf: [64]u8 = undefined;
    try std.testing.expectEqualStrings("\x7f", enc(.backspace, .{ .shift = true }, 0, 1, 0, &buf));
    try std.testing.expectEqualStrings("\x1b[27;2;127~", enc(.backspace, .{ .shift = true }, 0, 2, 0, &buf));
}
