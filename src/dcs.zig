//! DCS (ESC P): DECRQSS, XTGETTCAP, synchronized updates; sixel goes to the VT.

const std = @import("std");
const Vt = @import("vt.zig").VtState;
const CtlString = @import("ctlstring.zig");
const Identity = @import("identity.zig");
const Sixel = @import("sixel.zig");

pub fn dispatch(vt: *Vt, bytes: []const u8) void {
    if (bytes.len < 3 or bytes[0] != 0x1b or bytes[1] != 'P') return;

    var i: usize = 2;
    var priv: u8 = 0;
    if (i < bytes.len and ((bytes[i] >= 0x20 and bytes[i] <= 0x2F) or (bytes[i] >= 0x3C and bytes[i] <= 0x3F))) {
        priv = bytes[i];
        i += 1;
    }

    switch (priv) {
        '$' => if (i < bytes.len and bytes[i] == 'q') decrqss(vt, CtlString.payload(bytes, i + 1)),
        '=' => {
            // DCS = 1 s / DCS = 2 s  (iTerm synchronized updates)
            var p: u16 = 0;
            while (i < bytes.len and bytes[i] >= '0' and bytes[i] <= '9') : (i += 1) {
                p = p *% 10 +% (bytes[i] - '0');
            }
            if (i < bytes.len and bytes[i] == 's') {
                if (p == 1) vt.flags.sync_output = true;
                if (p == 2) vt.flags.sync_output = false;
            }
        },
        '+' => if (i < bytes.len and bytes[i] == 'q') xtgettcap(vt, CtlString.payload(bytes, i + 1)),
        else => if (Sixel.header(bytes)) |h| vt.feedSixel(h, bytes),
    }
}

fn decrqss(vt: *Vt, query: []const u8) void {
    if (query.len == 1 and query[0] == 'r') {
        const g = vt.grid();
        vt.respondFmt("\x1bP1$r{d};{d}r\x1b\\", .{ g.scroll_top + 1, g.scroll_bottom + 1 });
        return;
    }
    if (query.len == 1 and query[0] == 'm') {
        decrqssSgr(vt);
        return;
    }
    if (query.len == 2 and query[0] == ' ' and query[1] == 'q') {
        vt.respondFmt("\x1bP1$r{d} q\x1b\\", .{vt.cursorStyleParam()});
        return;
    }
    vt.respond("\x1bP0$r\x1b\\");
}

fn decrqssSgr(vt: *Vt) void {
    var buf: [128]u8 = undefined;
    var n: usize = 0;
    const a = vt.grid().pen.attrs;
    n = append(buf[0..], n, "0");
    if (a.bold) n = append(buf[0..], n, "1");
    if (a.dim) n = append(buf[0..], n, "2");
    if (a.italic) n = append(buf[0..], n, "3");
    switch (a.underline) {
        .none => {},
        .single => n = append(buf[0..], n, "4"),
        else => |style| {
            var tmp: [8]u8 = undefined;
            n = append(buf[0..], n, std.fmt.bufPrint(&tmp, "4:{d}", .{@backingInt(style)}) catch unreachable);
        },
    }
    if (a.blink) n = append(buf[0..], n, "5");
    if (a.inverse) n = append(buf[0..], n, "7");
    if (a.hidden) n = append(buf[0..], n, "8");
    if (a.strikethrough) n = append(buf[0..], n, "9");
    const pen = vt.grid().pen;
    var tmp: [24]u8 = undefined;
    if (pen.fg_index) |i| {
        n = append(buf[0..], n, std.fmt.bufPrint(&tmp, "38:5:{d}", .{i}) catch unreachable);
    } else if (a.fg_explicit) {
        n = append(buf[0..], n, std.fmt.bufPrint(&tmp, "38:2::{d}:{d}:{d}", .{ pen.fg.r, pen.fg.g, pen.fg.b }) catch unreachable);
    }
    if (a.bg_explicit) n = append(buf[0..], n, std.fmt.bufPrint(&tmp, "48:2::{d}:{d}:{d}", .{ pen.bg.r, pen.bg.g, pen.bg.b }) catch unreachable);
    if (a.ul_color) n = append(buf[0..], n, std.fmt.bufPrint(&tmp, "58:2::{d}:{d}:{d}", .{ pen.ul.r, pen.ul.g, pen.ul.b }) catch unreachable);
    if (n > 0) n -= 1;
    if (n < buf.len) {
        buf[n] = 'm';
        n += 1;
    }
    vt.respond("\x1bP1$r");
    vt.respond(buf[0..n]);
    vt.respond("\x1b\\");
}

fn append(buf: []u8, n: usize, s: []const u8) usize {
    if (n + s.len + 1 > buf.len) return n;
    @memcpy(buf[n .. n + s.len], s);
    buf[n + s.len] = ';';
    return n + s.len + 1;
}

const Cap = struct { name: []const u8, value: []const u8 };

const caps = [_]Cap{
    .{ .name = "TN", .value = Identity.term },
    .{ .name = "name", .value = Identity.term },
    .{ .name = "Co", .value = "256" },
    .{ .name = "colors", .value = "256" },
    .{ .name = "RGB", .value = "8" },
    .{ .name = "Tc", .value = "" },
    .{ .name = "bce", .value = "" },
    .{ .name = "kmous", .value = "\x1b[<" },
    .{ .name = "sitm", .value = "\x1b[3m" },
    .{ .name = "ritm", .value = "\x1b[23m" },
    .{ .name = "smul", .value = "\x1b[4m" },
    .{ .name = "rmul", .value = "\x1b[24m" },
};

fn xtgettcap(vt: *Vt, query: []const u8) void {
    var it = std.mem.splitScalar(u8, query, ';');
    while (it.next()) |hexname| {
        if (hexname.len == 0) continue;
        var name_buf: [32]u8 = undefined;
        const name = std.fmt.hexToBytes(&name_buf, hexname) catch {
            vt.respond("\x1bP0+r");
            vt.respond(hexname);
            vt.respond("\x1b\\");
            continue;
        };
        var found: ?[]const u8 = null;
        for (caps) |cap| {
            if (std.mem.eql(u8, cap.name, name)) {
                found = cap.value;
                break;
            }
        }
        if (found) |val| {
            var hex_val: [64]u8 = undefined;
            const hv = hexEncode(val, &hex_val);
            vt.respond("\x1bP1+r");
            vt.respond(hexname);
            vt.respond("=");
            vt.respond(hv);
            vt.respond("\x1b\\");
        } else {
            vt.respond("\x1bP0+r");
            vt.respond(hexname);
            vt.respond("\x1b\\");
        }
    }
}

fn hexEncode(s: []const u8, out: []u8) []u8 {
    const hex = "0123456789ABCDEF";
    var n: usize = 0;
    for (s) |b| {
        if (n + 2 > out.len) break;
        out[n] = hex[b >> 4];
        out[n + 1] = hex[b & 0xF];
        n += 2;
    }
    return out[0..n];
}
