//! OSC (ESC ]): what the application asks of the window, the desktop and
//! the palette. Unknown OSCs are ignored.

const std = @import("std");
const Debug = @import("debug.zig");
const Vt = @import("vt.zig").VtState;
const Host = @import("host.zig");
const CtlString = @import("ctlstring.zig");
const Color = @import("vt.zig").Color;

pub fn dispatch(vt: *Vt, bytes: []const u8) void {
    if (bytes.len < 3 or bytes[0] != 0x1b or bytes[1] != ']') return;

    var i: usize = 2;
    var id: u16 = 0;
    var have = false;
    while (i < bytes.len) : (i += 1) {
        const c = bytes[i];
        if (c >= '0' and c <= '9') {
            have = true;
            id = id *% 10 +% (c - '0');
        } else break;
    }
    if (!have) return;
    if (i < bytes.len and bytes[i] == ';') i += 1;
    const payload = CtlString.payload(bytes, i);
    if (Debug.live) vt.debug.last_osc = id;

    switch (id) {
        0, 2 => vt.host.setTitle(vt.allocator, payload),
        4 => osc4(vt, payload, bytes),
        8 => osc8(vt, payload),
        9 => osc9(vt, payload),
        99 => osc99(vt, payload),
        777 => osc777(vt, payload),
        556 => {
            Debug.applyOsc(&vt.debug.overlay, payload);
            vt.markDirtyAll();
        },
        176 => vt.host.setAppId(vt.allocator, payload),
        10, 11, 12, 17, 19 => oscColor(vt, payload, bytes, @fromBackingInt(@intCast(id))),
        22 => osc22(vt, payload),
        52 => osc52(vt, payload),
        66 => osc66(vt, payload),
        104 => osc104(vt, payload),
        110, 111, 112, 117, 119 => setDynamic(vt, @fromBackingInt(@intCast(id - 100)), null),
        else => {},
    }
}

fn osc8(vt: *Vt, payload: []const u8) void {
    // id=...;URI  — empty URI closes
    var i: usize = 0;
    while (i < payload.len and payload[i] != ';') i += 1;
    if (i >= payload.len) {
        vt.flags.osc8 = false;
        return;
    }
    const uri = payload[i + 1 ..];
    vt.flags.osc8 = uri.len > 0;
    // A target that cannot be stored still underlines (id 0: no click).
    vt.link_id = if (uri.len > 0) vt.hyperlinks.intern(vt.allocator, uri, vt.styles, vt.link_id) else 0;
}

fn oscNotify(vt: *Vt, title: []const u8, body: []const u8) void {
    std.log.debug("notify title={s} body={s}", .{ title, body });
    vt.host.notify(vt.allocator, title, body);
}

/// iTerm2 Growl: OSC 9 ; message. ConEmu/WT progress is OSC 9;4;... and cwd is OSC 9;9;path.
fn osc9(vt: *Vt, payload: []const u8) void {
    if (payload.len >= 2 and payload[0] == '4' and payload[1] == ';') {
        std.log.debug("osc 9 progress {s}", .{payload});
        return;
    }
    // OSC 9;9: the working directory (ConEmu), not a message.
    if (payload.len >= 2 and payload[0] == '9' and payload[1] == ';') return;
    if (payload.len == 0) return;
    oscNotify(vt, "", payload);
}

fn osc99(vt: *Vt, payload: []const u8) void {
    if (payload.len == 0) return;
    const semi = std.mem.lastIndexOfScalar(u8, payload, ';');
    const params = if (semi) |n| payload[0..n] else payload;
    const text = if (semi) |n| payload[n + 1 ..] else payload;
    if (std.mem.indexOfScalar(u8, params, '=') != null) {
        if (kittyNotifyClose(params) or text.len == 0) return;
        if (kittyNotifyTitle(params)) oscNotify(vt, text, "") else oscNotify(vt, "", text);
        return;
    }
    if (semi) |n| {
        oscNotify(vt, payload[0..n], payload[n + 1 ..]);
    } else {
        oscNotify(vt, "", payload);
    }
}

fn kittyNotifyClose(params: []const u8) bool {
    var it = std.mem.splitScalar(u8, params, ':');
    while (it.next()) |kv| {
        if (kv.len >= 3 and kv[0] == 'd' and kv[1] == '=' and kv[2] == '2') return true;
    }
    return false;
}

fn kittyNotifyTitle(params: []const u8) bool {
    var it = std.mem.splitScalar(u8, params, ':');
    while (it.next()) |kv| {
        if (std.mem.eql(u8, kv, "p=title")) return true;
    }
    return false;
}

fn osc777(vt: *Vt, payload: []const u8) void {
    if (!std.mem.startsWith(u8, payload, "notify;")) return;
    const rest = payload["notify;".len..];
    if (std.mem.indexOfScalar(u8, rest, ';')) |n| {
        oscNotify(vt, rest[0..n], rest[n + 1 ..]);
    } else {
        oscNotify(vt, "", rest);
    }
}

fn osc22(vt: *Vt, payload: []const u8) void {
    vt.host.setPointer(.named(std.mem.trim(u8, payload, " \t")));
}

fn osc52(vt: *Vt, payload: []const u8) void {
    const semi = std.mem.indexOfScalar(u8, payload, ';') orelse return;
    const which = payload[0..semi];
    const data = payload[semi + 1 ..];
    if (data.len == 1 and data[0] == '?') return; // query: ignored
    var into: Host.Clipboards = .{
        .clipboard = which.len == 0 or std.mem.indexOfScalar(u8, which, 'c') != null,
        .primary = std.mem.indexOfScalar(u8, which, 'p') != null or std.mem.indexOfScalar(u8, which, 's') != null,
    };
    if (!into.any()) into.clipboard = true;
    const dec = CtlString.decodeBase64(vt.allocator, data) orelse return;
    defer vt.allocator.free(dec);
    vt.host.setClipboard(vt.allocator, dec, into);
}

fn osc66(vt: *Vt, payload: []const u8) void {
    const semi = std.mem.indexOfScalar(u8, payload, ';') orelse return;
    const text = payload[semi + 1 ..];
    if (text.len == 0) return;
    if (std.unicode.Utf8View.init(text)) |view| {
        var it = view.iterator();
        while (it.nextCodepoint()) |cp| vt.printCodepoint(cp);
    } else |_| {
        for (text) |b| vt.printCodepoint(b);
    }
}

fn osc4(vt: *Vt, payload: []const u8, raw: []const u8) void {
    var rest = payload;
    while (rest.len > 0) {
        const idx_end = std.mem.indexOfScalar(u8, rest, ';') orelse break;
        const idx = std.fmt.parseInt(u16, rest[0..idx_end], 10) catch break;
        rest = rest[idx_end + 1 ..];
        const spec_end = std.mem.indexOfScalar(u8, rest, ';') orelse rest.len;
        const spec = rest[0..spec_end];
        if (idx > 255) break;
        if (spec.len == 1 and spec[0] == '?') {
            var prefix: [8]u8 = undefined;
            replyColor(vt, std.fmt.bufPrint(&prefix, "4;{d}", .{idx}) catch unreachable, vt.table[idx], raw);
        } else if (parseColorSpec(spec)) |c| {
            vt.setIndexColor(@intCast(idx), c);
        }
        if (spec_end == rest.len) break;
        rest = rest[spec_end + 1 ..];
    }
}

fn osc104(vt: *Vt, payload: []const u8) void {
    if (payload.len == 0) return vt.resetPalette();
    var it = std.mem.splitScalar(u8, payload, ';');
    while (it.next()) |part| {
        if (part.len == 0) continue;
        const idx = std.fmt.parseInt(u8, part, 10) catch continue;
        vt.resetIndexColor(idx);
    }
    vt.markDirtyAll();
}

/// A dynamic color OSC sets or queries: 10 fg, 11 bg, 12 cursor, 17
/// selection bg, 19 selection fg.
const Dynamic = enum(u16) { fg = 10, bg = 11, cursor = 12, sel_bg = 17, sel_fg = 19 };

fn oscColor(vt: *Vt, payload: []const u8, raw: []const u8, which: Dynamic) void {
    if (payload.len == 1 and payload[0] == '?') {
        const c = switch (which) {
            .fg => vt.scheme.fg,
            .bg => vt.scheme.bg,
            .cursor => vt.scheme.cursor,
            .sel_fg => vt.sel_fg orelse vt.scheme.fg,
            .sel_bg => vt.sel_bg orelse vt.scheme.bg,
        };
        var prefix: [8]u8 = undefined;
        return replyColor(vt, std.fmt.bufPrint(&prefix, "{d}", .{@backingInt(which)}) catch unreachable, c, raw);
    }
    setDynamic(vt, which, parseColorSpec(payload) orelse return);
}

/// Set a dynamic color, or reset it (OSC 110+) when `color` is null.
fn setDynamic(vt: *Vt, which: Dynamic, color: ?Color) void {
    switch (which) {
        .fg => vt.setDefaultColor(true, color orelse vt.orig.fg),
        .bg => vt.setDefaultColor(false, color orelse vt.orig.bg),
        .cursor => vt.scheme.cursor = color orelse vt.orig.cursor,
        .sel_fg => vt.sel_fg = color,
        .sel_bg => vt.sel_bg = color,
    }
    vt.markDirtyAll();
}

/// OSC `prefix` ; rgb:rrrr/gggg/bbbb, terminated like the query.
fn replyColor(vt: *Vt, prefix: []const u8, c: Color, raw: []const u8) void {
    vt.respondFmt("\x1b]{s};rgb:{x:0>2}{x:0>2}/{x:0>2}{x:0>2}/{x:0>2}{x:0>2}{s}", .{
        prefix, c.r, c.r, c.g, c.g, c.b, c.b, CtlString.terminator(raw),
    });
}

fn parseColorSpec(s: []const u8) ?Color {
    var t = std.mem.trim(u8, s, " \t");
    if (std.mem.startsWith(u8, t, "rgba:")) {
        t = t[5..];
        var it = std.mem.splitScalar(u8, t, '/');
        const rs = it.next() orelse return null;
        const gs = it.next() orelse return null;
        const bs = it.next() orelse return null;
        const as = it.next() orelse return null;
        return .{
            .r = hexComp(rs) orelse return null,
            .g = hexComp(gs) orelse return null,
            .b = hexComp(bs) orelse return null,
            .a = hexComp(as) orelse return null,
        };
    }
    if (std.mem.startsWith(u8, t, "rgb:")) {
        t = t[4..];
        var it = std.mem.splitScalar(u8, t, '/');
        const rs = it.next() orelse return null;
        const gs = it.next() orelse return null;
        const bs = it.next() orelse return null;
        return .{
            .r = hexComp(rs) orelse return null,
            .g = hexComp(gs) orelse return null,
            .b = hexComp(bs) orelse return null,
        };
    }
    if (t.len > 0 and t[0] == '#') t = t[1..];
    return switch (t.len) {
        3 => Color{
            .r = (hexNibble(t[0]) orelse return null) * 17,
            .g = (hexNibble(t[1]) orelse return null) * 17,
            .b = (hexNibble(t[2]) orelse return null) * 17,
        },
        6 => Color{
            .r = hexByte(t[0..2]) orelse return null,
            .g = hexByte(t[2..4]) orelse return null,
            .b = hexByte(t[4..6]) orelse return null,
        },
        8 => Color{
            .r = hexByte(t[0..2]) orelse return null,
            .g = hexByte(t[2..4]) orelse return null,
            .b = hexByte(t[4..6]) orelse return null,
            .a = hexByte(t[6..8]) orelse return null,
        },
        12 => Color{
            .r = hexByte(t[0..2]) orelse return null,
            .g = hexByte(t[4..6]) orelse return null,
            .b = hexByte(t[8..10]) orelse return null,
        },
        else => null,
    };
}

fn hexComp(s: []const u8) ?u8 {
    const v = std.fmt.parseInt(u32, s, 16) catch return null;
    return switch (s.len) {
        1 => @intCast(v * 17),
        2 => @truncate(v),
        3 => @truncate(v >> 4),
        4 => @truncate(v >> 8),
        else => null,
    };
}

fn hexNibble(c: u8) ?u8 {
    return std.fmt.charToDigit(c, 16) catch null;
}

fn hexByte(s: []const u8) ?u8 {
    const hi = hexNibble(s[0]) orelse return null;
    const lo = hexNibble(s[1]) orelse return null;
    return (hi << 4) | lo;
}
