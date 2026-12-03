//! Startup and reload problems (config, fonts) for the user to see.
const std = @import("std");
const builtin = @import("builtin");

// GUI-subsystem Windows builds and macOS apps
// launched from Finder have no visible stderr, so messages are also kept in a
// small bounded buffer that main feeds to the terminal as text.
var diag_store: [2048]u8 = undefined;
var diag_len: usize = 0;
var diag_visible_override: ?bool = null;

fn stderrIsTerminal() bool {
    if (builtin.os.tag == .windows) {
        const h = GetStdHandle(@bitCast(@as(i32, -12)));
        var mode: u32 = 0;
        return h != null and GetConsoleMode(h, &mode) != 0;
    }
    if (!builtin.link_libc) return true;
    return std.c.isatty(2) != 0;
}

extern "kernel32" fn GetStdHandle(id: u32) callconv(.winapi) ?*anyopaque;
extern "kernel32" fn GetConsoleMode(h: ?*anyopaque, mode: *u32) callconv(.winapi) i32;

/// Reports to stderr and, when stderr is not a terminal, queues the message
/// for display inside the window. Dropped when the buffer is full.
pub fn report(comptime fmt: []const u8, args: anytype) void {
    if (!builtin.is_test) std.debug.print("velocitty: " ++ fmt ++ "\n", args);
    if (diag_visible_override orelse stderrIsTerminal()) return;
    var tmp: [512]u8 = undefined;
    // Plain text: the queue is fed through `VtState.feedText`, which prints
    // and runs C0 controls but does not parse escape sequences.
    const msg = std.fmt.bufPrint(&tmp, "velocitty: " ++ fmt ++ "\r\n", args) catch tmp[0..0];
    if (diag_len + msg.len > diag_store.len) return;
    @memcpy(diag_store[diag_len..][0..msg.len], msg);
    diag_len += msg.len;
}

/// Returns queued diagnostics (valid until the next `report`) and clears them.
pub fn take() []const u8 {
    const out = diag_store[0..diag_len];
    diag_len = 0;
    return out;
}

test "diagnostics queue is bounded and drained" {
    diag_visible_override = false;
    defer diag_visible_override = null;
    _ = take();
    report("invalid config {s} line {d}", .{ "x.toml", 3 });
    const got = take();
    try std.testing.expect(std.mem.indexOf(u8, got, "x.toml line 3") != null);
    try std.testing.expectEqual(@as(usize, 0), take().len);
    // Full: a report that does not fit is dropped whole, never cut.
    const filler = "filler filler filler filler filler filler";
    for (0..100) |_| report(filler, .{});
    const full = take();
    try std.testing.expect(full.len > diag_store.len / 2);
    try std.testing.expect(std.mem.endsWith(u8, full, filler ++ "\r\n"));
}
