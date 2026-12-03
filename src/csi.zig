//! CSI (ESC [) parse + apply, following foot's ctlseqs.

const std = @import("std");
const Vt = @import("vt.zig").VtState;
const Color = @import("vt.zig").Color;

const Parse = @import("csiparse.zig");
const Identity = @import("identity.zig");

const Param = Parse.Param;
const Seq = Parse.Seq;
const pget = Parse.param;
const sat16 = Parse.sat16;

/// Parse `seq` into `bufs` (for callers without a scanner result).
pub fn parse(seq: []const u8, bufs: *Parse.Bufs) Seq {
    return Parse.parse(seq, &bufs.params, &bufs.subs);
}

pub fn apply(seq: Seq, vt: *Vt) void {
    // SGR is the only control that keeps a grapheme cluster open.
    if (seq.final != 'm' or seq.private != 0) vt.join.ok = false;
    if (seq.final == 0) return;

    switch (seq.private) {
        0 => applyAnsi(seq, vt),
        '?' => applyDec(seq, vt),
        '>' => applyGt(seq, vt),
        '<' => applyLt(seq, vt),
        ' ' => applySpace(seq, vt),
        '!' => if (seq.final == 'p') vt.softReset(),
        '=' => applyEq(seq, vt),
        '$' => applyDollar(seq, vt),
        '#' => applyHash(seq, vt),
        Parse.privates("?$") => applyDecDollar(seq, vt),
        else => {},
    }
}

fn applyAnsi(seq: Seq, vt: *Vt) void {
    const final = seq.final;
    const params = seq.params;
    const p0 = sat16(seq.value(0));
    const n1 = sat16(pget(params, 0, 1));

    switch (final) {
        'b' => vt.rep(n1),
        'c' => if (p0 == 0) vt.respond(Identity.da1),
        'd' => vt.cup(n1, vt.grid().cursor.col + 1),
        'm' => sgr(seq, vt),
        'n' => switch (p0) {
            5 => vt.respond("\x1b[0n"),
            6 => respondCursor(vt),
            else => {},
        },
        'A' => vt.cuu(n1),
        'e', 'B' => vt.cud(n1),
        'a', 'C' => vt.cuf(n1),
        'D' => vt.cub(n1),
        'E' => {
            vt.cud(n1);
            vt.carriageReturn();
        },
        'F' => {
            vt.cuu(n1);
            vt.carriageReturn();
        },
        'g' => vt.tabClear(p0),
        '`', 'G' => vt.setCol(n1 -| 1),
        'f', 'H' => vt.cup(n1, sat16(pget(params, 1, 1))),
        'J' => vt.ed(p0),
        'K' => vt.el(p0),
        'L' => {
            vt.il(n1);
            vt.carriageReturn();
        },
        'M' => {
            vt.dl(n1);
            vt.carriageReturn();
        },
        'P' => vt.dch(n1),
        '@' => vt.ich(n1),
        'S' => vt.regionScrollUp(n1),
        'T' => vt.regionScrollDown(n1),
        'X' => vt.ech(n1),
        'I' => vt.tabForward(n1),
        'Z' => vt.tabBackN(n1),
        'h' => {
            var buf: [Parse.max_params]u32 = undefined;
            vt.setMode(copyParams(params, &buf), true);
        },
        'l' => {
            var buf: [Parse.max_params]u32 = undefined;
            vt.setMode(copyParams(params, &buf), false);
        },
        'r' => vt.decstbm(p0, sat16(seq.value(1))),
        's' => vt.saveCursor(),
        'u' => vt.restoreCursor(),
        't' => windowOp(seq, vt),
        else => {},
    }
}

fn applyDec(seq: Seq, vt: *Vt) void {
    const final = seq.final;
    const params = seq.params;
    const p0 = seq.value(0);
    switch (final) {
        'h' => {
            var buf: [Parse.max_params]u32 = undefined;
            vt.setPrivate(copyParams(params, &buf), true);
        },
        'l' => {
            var buf: [Parse.max_params]u32 = undefined;
            vt.setPrivate(copyParams(params, &buf), false);
        },
        's' => {
            var buf: [Parse.max_params]u32 = undefined;
            vt.savePrivate(copyParams(params, &buf));
        },
        'r' => {
            var buf: [Parse.max_params]u32 = undefined;
            vt.restorePrivate(copyParams(params, &buf));
        },
        'n' => switch (p0) {
            6 => respondCursor(vt),
            996 => vt.reportTheme(),
            998 => vt.reportVisibility(),
            else => {},
        },
        'm' => xtqmodkeys(params, vt),
        'u' => vt.kittyKbdQuery(),
        'S' => vt.xtsmgraphics(
            pget(params, 0, 0),
            pget(params, 1, 0),
            pget(params, 2, 0),
            seq.value(3),
        ),
        else => {},
    }
}

fn applyGt(seq: Seq, vt: *Vt) void {
    const final = seq.final;
    const params = seq.params;
    const p0 = seq.value(0);
    switch (final) {
        'c' => if (p0 == 0) vt.respond(Identity.da2),
        'm' => {
            var buf: [Parse.max_params]u32 = undefined;
            vt.setModifyKeys(copyParams(params, &buf));
        },
        'n' => if (pget(params, 0, 2) == 4) {
            vt.modify_other_keys = Vt.default_modify_other_keys;
        },
        'u' => vt.kittyKbdPush(p0),
        'q' => if (p0 == 0) vt.respond(Identity.xtversion),
        else => {},
    }
}

fn applyLt(seq: Seq, vt: *Vt) void {
    const final = seq.final;
    const params = seq.params;
    if (final == 'u') vt.kittyKbdPop(pget(params, 0, 1));
}

fn applySpace(seq: Seq, vt: *Vt) void {
    if (seq.final == 'q') vt.setCursorStyle(seq.value(0));
}

fn applyEq(seq: Seq, vt: *Vt) void {
    const final = seq.final;
    const params = seq.params;
    switch (final) {
        'c' => if (pget(params, 0, 0) == 0) vt.respond(Identity.da3),
        'u' => vt.kittyKbdSet(pget(params, 0, 0), pget(params, 1, 1)),
        else => {},
    }
}

fn applyDollar(seq: Seq, vt: *Vt) void {
    const final = seq.final;
    const params = seq.params;
    var buf: [Parse.max_params]u32 = undefined;
    switch (final) {
        'r' => vt.deccara(rectAt(params, 0, vt), copyParams(params[@min(4, params.len)..], &buf)),
        't' => vt.decrara(rectAt(params, 0, vt), copyParams(params[@min(4, params.len)..], &buf)),
        // Only page 1 exists: a copy from or to another page does nothing.
        'v' => if (pget(params, 4, 1) == 1 and pget(params, 7, 1) == 1) {
            vt.deccra(rectAt(params, 0, vt), pget(params, 5, 1) - 1, pget(params, 6, 1) - 1);
        },
        'x' => vt.decfra(pget(params, 0, 0), rectAt(params, 1, vt)),
        'z' => vt.decera(rectAt(params, 0, vt)),
        'p' => {
            const mode = pget(params, 0, 0);
            vt.respondFmt("\x1b[{d};{d}$y", .{ mode, vt.ansiMode(mode) });
        },
        else => {},
    }
}

/// The rectangle `top;left;bottom;right` from parameter `first` on
/// (defaults: the whole screen), 0-based.
fn rectAt(params: []const Param, first: usize, vt: *const Vt) Vt.Rect {
    return .{
        .top = pget(params, first + 0, 1) - 1,
        .left = pget(params, first + 1, 1) - 1,
        .bottom = pget(params, first + 2, vt.rows) - 1,
        .right = pget(params, first + 3, vt.cols) - 1,
    };
}

fn applyHash(seq: Seq, vt: *Vt) void {
    const final = seq.final;
    const params = seq.params;
    const p0 = pget(params, 0, 0);
    switch (final) {
        'P' => vt.xtPushColors(p0),
        'Q' => vt.xtPopColors(p0),
        'R' => vt.xtReportColors(),
        else => {},
    }
}

fn applyDecDollar(seq: Seq, vt: *Vt) void {
    const final = seq.final;
    const params = seq.params;
    if (final != 'p') return;
    const param = pget(params, 0, 0);
    vt.respondFmt("\x1b[?{d};{d}$y", .{ param, vt.privateMode(param) });
}

fn xtqmodkeys(params: []const Param, vt: *Vt) void {
    const resource = pget(params, 0, 0);
    const value: u16 = switch (resource) {
        0 => 0,
        1, 2 => 1,
        4 => if (vt.modify_other_keys == 2) 2 else 1,
        else => return,
    };
    vt.respondFmt("\x1b[>{d};{d}m", .{ resource, value });
}

fn windowOp(seq: Seq, vt: *Vt) void {
    const op = seq.value(0);
    const p1 = seq.value(1);
    switch (op) {
        11 => vt.respond("\x1b[1t"),
        13 => vt.respond("\x1b[3;0;0t"),
        14 => {
            const w = vt.pixelWidth(p1 == 2);
            const h = vt.pixelHeight(p1 == 2);
            vt.respondFmt("\x1b[4;{d};{d}t", .{ h, w });
        },
        15 => vt.respondFmt("\x1b[5;{d};{d}t", .{ vt.pixelHeight(true), vt.pixelWidth(true) }),
        16 => vt.respondFmt("\x1b[6;{d};{d}t", .{ vt.cell_px_h, vt.cell_px_w }),
        18 => vt.respondFmt("\x1b[8;{d};{d}t", .{ vt.rows, vt.cols }),
        19 => vt.respondFmt("\x1b[9;{d};{d}t", .{ vt.rows, vt.cols }),
        22 => if (p1 == 0 or p1 == 2) vt.host.pushTitle(vt.allocator),
        23 => if (p1 == 0 or p1 == 2) vt.host.popTitle(vt.allocator),
        else => {},
    }
}

fn respondCursor(vt: *Vt) void {
    const row = vt.cursorReportRow();
    const col = @min(vt.grid().cursor.col, vt.cols - 1) + 1;
    vt.respondFmt("\x1b[{d};{d}R", .{ row, col });
}

fn copyParams(params: []const Param, buf: *[Parse.max_params]u32) []const u32 {
    const n = @min(params.len, buf.len);
    for (params[0..n], 0..) |p, i| buf[i] = p.value;
    return buf[0..n];
}

fn sgr(seq: Seq, vt: *Vt) void {
    const params = seq.params;
    if (params.len == 0) {
        vt.resetPen();
        return;
    }

    var i: usize = 0;
    while (i < params.len) {
        const p = params[i];
        const g = vt.grid();
        switch (p.value) {
            0 => vt.resetPen(),
            1 => g.pen.attrs.bold = true,
            2 => g.pen.attrs.dim = true,
            3 => g.pen.attrs.italic = true,
            4 => sgrUnderline(vt, seq.subsOf(p)),
            5 => g.pen.attrs.blink = true,
            6 => {}, // rapid blink ignored (foot)
            7 => g.pen.attrs.inverse = true,
            8 => g.pen.attrs.hidden = true,
            9 => g.pen.attrs.strikethrough = true,
            21 => g.pen.attrs.underline = .double,
            22 => {
                g.pen.attrs.bold = false;
                g.pen.attrs.dim = false;
            },
            23 => g.pen.attrs.italic = false,
            24 => g.pen.attrs.underline = .none,
            25, 26 => g.pen.attrs.blink = false,
            27 => g.pen.attrs.inverse = false,
            28 => g.pen.attrs.hidden = false,
            29 => g.pen.attrs.strikethrough = false,
            30...37 => vt.setFgIndex(p.value - 30),
            39 => vt.setPenColor(.fg, null),
            40...47 => vt.setPenColor(.bg, vt.colorIndex(p.value - 40)),
            49 => vt.setPenColor(.bg, null),
            38 => i += sgrColor(vt, seq, i, .fg),
            48 => i += sgrColor(vt, seq, i, .bg),
            58 => i += sgrColor(vt, seq, i, .ul),
            59 => vt.clearUnderlineColor(),
            90...97 => vt.setFgIndex(p.value - 90 + 8),
            100...107 => vt.setPenColor(.bg, vt.colorIndex(p.value - 100 + 8)),
            else => {},
        }
        i += 1;
    }
}

fn sgrUnderline(vt: *Vt, sub: []const u32) void {
    vt.grid().pen.attrs.underline = if (sub.len == 0) .single else switch (sub[0]) {
        0...5 => |style| @fromBackingInt(@intCast(style)),
        else => .single,
    };
}

const ColorTarget = enum { fg, bg, ul };

fn sgrColor(vt: *Vt, seq: Seq, i: usize, target: ColorTarget) usize {
    const params = seq.params;
    const p = params[i];
    const sub = seq.subsOf(p);
    if (sub.len >= 2 and sub[0] == 5) {
        applyIndexed(vt, sub[1], target);
        return 0;
    }
    if (sub.len >= 4 and sub[0] == 2) {
        const have_cs = sub.len >= 5;
        const r_i: usize = if (have_cs) 2 else 1;
        applyRgb(vt, sub[r_i], sub[r_i + 1], sub[r_i + 2], target);
        return 0;
    }
    if (i + 1 >= params.len) return 0;
    if (params[i + 1].value == 5) {
        if (i + 2 >= params.len) return params.len - i - 1;
        applyIndexed(vt, params[i + 2].value, target);
        return 2;
    }
    if (params[i + 1].value == 2) {
        const rest = params.len - i - 1;
        if (rest >= 4) {
            applyRgb(vt, params[i + 2].value, params[i + 3].value, params[i + 4].value, target);
            return 4;
        }
        return rest;
    }
    return 1;
}

fn applyIndexed(vt: *Vt, idx: u32, target: ColorTarget) void {
    const c = vt.colorIndex(idx);
    switch (target) {
        .fg => vt.setFgIndex(idx),
        .bg => vt.setPenColor(.bg, c),
        .ul => vt.setUnderlineColor(c),
    }
}

fn applyRgb(vt: *Vt, r: u32, g: u32, b: u32, target: ColorTarget) void {
    const c = Color{
        .r = clip(r),
        .g = clip(g),
        .b = clip(b),
    };
    switch (target) {
        .fg => vt.setPenColor(.fg, c),
        .bg => vt.setPenColor(.bg, c),
        .ul => vt.setUnderlineColor(c),
    }
}

fn clip(v: u32) u8 {
    return @truncate(@min(v, 255));
}
