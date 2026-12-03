const std = @import("std");

pub const Stage = enum { main, config, monitor, fonts, window, pty, state, key, frame };

var enabled = false;
var seen: std.EnumSet(Stage) = .empty;

pub fn init() void {
    enabled = @import("env.zig").get("VELOCITTY_STARTUP_TRACE") != null;
}

pub fn mark(stage: Stage) void {
    if (!enabled or seen.contains(stage)) return;
    seen.insert(stage);
    const now = std.Io.Timestamp.now(std.Io.Threaded.global_single_threaded.io(), .awake);
    std.debug.print("startup {s} {d}\n", .{ @tagName(stage), now.nanoseconds });
}
