//! The debug-only visual overlay's state (OSC 556 / CSI ? 556).
const std = @import("std");
const builtin = @import("builtin");

/// What the debug HUD shows about a terminal.
pub const State = struct {
    overlay: Overlay = .{},
    /// The last OSC's number; 0 if none since a reset.
    last_osc: u16 = 0,
};

/// Layers for the debug-only visual overlay (OSC 556 / CSI ? 556).
/// No-ops in Release*; the sequence is ignored so it cannot leak into builds.
pub const Overlay = packed struct(u8) {
    grid: bool = false,
    wrap: bool = false,
    lcf: bool = false,
    cursor: bool = false,
    dirty: bool = false,
    region: bool = false,
    wide: bool = false,
    hud: bool = false,

    pub const none: Overlay = .{};
    pub const all: Overlay = .{
        .grid = true,
        .wrap = true,
        .lcf = true,
        .cursor = true,
        .dirty = true,
        .region = true,
        .wide = true,
        .hud = true,
    };

    pub fn any(self: Overlay) bool {
        return @as(u8, @bitCast(self)) != 0;
    }
};

pub const live = builtin.mode == .debug;

pub fn parseOsc(payload: []const u8) Overlay {
    const s = std.mem.trim(u8, payload, " \t\r\n");
    if (s.len == 0) return Overlay.all;
    if (std.ascii.eqlIgnoreCase(s, "on") or std.ascii.eqlIgnoreCase(s, "all") or std.mem.eql(u8, s, "1")) return Overlay.all;
    if (std.ascii.eqlIgnoreCase(s, "off") or std.mem.eql(u8, s, "0")) return Overlay.none;

    var out: Overlay = .{};
    var it = std.mem.tokenizeAny(u8, s, ",; \t");
    while (it.next()) |tok| {
        if (std.ascii.eqlIgnoreCase(tok, "grid")) {
            out.grid = true;
        } else if (std.ascii.eqlIgnoreCase(tok, "wrap")) {
            out.wrap = true;
        } else if (std.ascii.eqlIgnoreCase(tok, "lcf")) {
            out.lcf = true;
        } else if (std.ascii.eqlIgnoreCase(tok, "cursor")) {
            out.cursor = true;
        } else if (std.ascii.eqlIgnoreCase(tok, "dirty")) {
            out.dirty = true;
        } else if (std.ascii.eqlIgnoreCase(tok, "region")) {
            out.region = true;
        } else if (std.ascii.eqlIgnoreCase(tok, "wide")) {
            out.wide = true;
        } else if (std.ascii.eqlIgnoreCase(tok, "hud")) {
            out.hud = true;
        } else if (std.ascii.eqlIgnoreCase(tok, "all") or std.ascii.eqlIgnoreCase(tok, "on")) {
            return Overlay.all;
        } else if (std.ascii.eqlIgnoreCase(tok, "off")) {
            return Overlay.none;
        }
    }
    return out;
}

pub fn applyOsc(overlay: *Overlay, payload: []const u8) void {
    if (!live) {
        overlay.* = Overlay.none;
        return;
    }
    overlay.* = parseOsc(payload);
}

pub fn applyDec(overlay: *Overlay, enable: bool) void {
    if (!live) {
        overlay.* = Overlay.none;
        return;
    }
    overlay.* = if (enable) Overlay.all else Overlay.none;
}

test "parse osc 556" {
    try std.testing.expectEqual(Overlay.all, parseOsc(""));
    try std.testing.expectEqual(Overlay.all, parseOsc("all"));
    try std.testing.expectEqual(Overlay.all, parseOsc("ON"));
    try std.testing.expectEqual(Overlay.none, parseOsc("off"));
    try std.testing.expectEqual(Overlay.none, parseOsc("0"));
    const w = parseOsc("wrap,lcf");
    try std.testing.expect(w.wrap and w.lcf and !w.grid and !w.hud);
    const g = parseOsc("grid hud");
    try std.testing.expect(g.grid and g.hud and !g.dirty);
}
