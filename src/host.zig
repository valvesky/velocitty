//! What a terminal asks of its window and desktop (title, app id, pointer,
//! clipboard, notifications), kept until the app takes it.
const std = @import("std");

/// Mouse pointer shapes an application may ask for.
pub const Pointer = enum {
    default,
    text,
    hand,
    wait,
    crosshair,
    not_allowed,
    help,

    /// The shape for a CSS or X cursor name (OSC 22); unknown names are the default.
    pub fn named(name: []const u8) Pointer {
        const names = [_]struct { Pointer, []const []const u8 }{
            .{ .default, &.{ "default", "arrow", "left_ptr" } },
            .{ .text, &.{ "text", "xterm", "ibeam", "IBeam" } },
            .{ .hand, &.{ "pointer", "hand", "hand2", "pointing_hand" } },
            .{ .wait, &.{ "wait", "watch", "progress" } },
            .{ .crosshair, &.{ "crosshair", "cross" } },
            .{ .not_allowed, &.{ "not-allowed", "pirate", "X_cursor" } },
            .{ .help, &.{ "help", "question_arrow" } },
        };
        for (names) |entry| for (entry[1]) |n| if (std.mem.eql(u8, name, n)) return entry[0];
        return .default;
    }
};

/// Which selections an OSC 52 write sets.
pub const Clipboards = packed struct(u2) {
    clipboard: bool = false,
    primary: bool = false,

    pub fn any(self: Clipboards) bool {
        return self.clipboard or self.primary;
    }
};

/// Everything asked for since the last `Outbox.take`. Slices stay valid
/// until the terminal is fed again.
pub const Requests = struct {
    title: ?[]const u8 = null,
    app_id: ?[]const u8 = null,
    pointer: ?Pointer = null,
    clipboard: ?struct { text: []const u8, into: Clipboards } = null,
    notification: ?struct { title: []const u8, body: []const u8 } = null,
};

pub const Outbox = struct {
    title: std.ArrayListUnmanaged(u8) = .empty,
    title_changed: bool = false,
    /// XTPUSHTITLE/XTPOPTITLE.
    title_stack: std.ArrayListUnmanaged([]u8) = .empty,
    app_id: std.ArrayListUnmanaged(u8) = .empty,
    app_id_changed: bool = false,
    /// The shape the application last asked for.
    pointer: Pointer = .default,
    pointer_changed: bool = false,
    clip: std.ArrayListUnmanaged(u8) = .empty,
    clip_into: Clipboards = .{},
    notify_title: std.ArrayListUnmanaged(u8) = .empty,
    notify_body: std.ArrayListUnmanaged(u8) = .empty,
    notify_pending: bool = false,

    pub fn deinit(self: *Outbox, allocator: std.mem.Allocator) void {
        self.title.deinit(allocator);
        for (self.title_stack.items) |t| allocator.free(t);
        self.title_stack.deinit(allocator);
        self.app_id.deinit(allocator);
        self.clip.deinit(allocator);
        self.notify_title.deinit(allocator);
        self.notify_body.deinit(allocator);
        self.* = .{};
    }

    pub fn setTitle(self: *Outbox, allocator: std.mem.Allocator, title: []const u8) void {
        self.title_changed = store(&self.title, allocator, title);
    }

    pub fn pushTitle(self: *Outbox, allocator: std.mem.Allocator) void {
        if (self.title_stack.items.len >= 128) return;
        const copy = allocator.dupe(u8, self.title.items) catch return;
        self.title_stack.append(allocator, copy) catch allocator.free(copy);
    }

    pub fn popTitle(self: *Outbox, allocator: std.mem.Allocator) void {
        const copy = self.title_stack.pop() orelse return;
        defer allocator.free(copy);
        self.setTitle(allocator, copy);
    }

    pub fn setAppId(self: *Outbox, allocator: std.mem.Allocator, id: []const u8) void {
        self.app_id_changed = store(&self.app_id, allocator, id);
    }

    pub fn setPointer(self: *Outbox, pointer: Pointer) void {
        self.pointer = pointer;
        self.pointer_changed = true;
    }

    pub fn setClipboard(self: *Outbox, allocator: std.mem.Allocator, text: []const u8, into: Clipboards) void {
        self.clip_into = if (store(&self.clip, allocator, text)) into else .{};
    }

    pub fn notify(self: *Outbox, allocator: std.mem.Allocator, title: []const u8, body: []const u8) void {
        self.notify_pending = store(&self.notify_title, allocator, title) and store(&self.notify_body, allocator, body);
    }

    /// The requests made since the last take.
    pub fn take(self: *Outbox) Requests {
        var r: Requests = .{};
        if (self.title_changed) r.title = self.title.items;
        if (self.app_id_changed) r.app_id = self.app_id.items;
        if (self.pointer_changed) r.pointer = self.pointer;
        if (self.clip_into.any()) r.clipboard = .{ .text = self.clip.items, .into = self.clip_into };
        if (self.notify_pending) r.notification = .{ .title = self.notify_title.items, .body = self.notify_body.items };
        self.title_changed = false;
        self.app_id_changed = false;
        self.pointer_changed = false;
        self.clip_into = .{};
        self.notify_pending = false;
        return r;
    }

    /// Replace `list` with `bytes`; false (list empty) when out of memory.
    fn store(list: *std.ArrayListUnmanaged(u8), allocator: std.mem.Allocator, bytes: []const u8) bool {
        list.clearRetainingCapacity();
        list.appendSlice(allocator, bytes) catch return false;
        return true;
    }
};

test "requests are taken once and a failed store requests nothing" {
    var failing = std.testing.FailingAllocator.init(std.testing.allocator, .{});
    const gpa = failing.allocator();
    var out: Outbox = .{};
    defer out.deinit(gpa);
    out.setPointer(.named("hand2"));
    out.setClipboard(gpa, "x", .{ .primary = true });
    var r = out.take();
    try std.testing.expectEqual(Pointer.hand, r.pointer.?);
    try std.testing.expectEqualStrings("x", r.clipboard.?.text);
    try std.testing.expect(r.clipboard.?.into.primary and !r.clipboard.?.into.clipboard);
    try std.testing.expect(r.title == null);
    r = out.take();
    try std.testing.expect(r.pointer == null and r.clipboard == null);

    // A failed store also withdraws an earlier untaken request.
    out.setAppId(gpa, "first");
    out.setClipboard(gpa, "first", .{ .clipboard = true });
    failing.fail_index = failing.alloc_index;
    failing.resize_fail_index = failing.resize_index;
    const long: [256]u8 = @splat('x'); // past the first stores' capacity
    out.setAppId(gpa, &long);
    out.setClipboard(gpa, &long, .{ .clipboard = true });
    out.setTitle(gpa, "title");
    out.notify(gpa, "a", "b");
    r = out.take();
    try std.testing.expect(r.notification == null and r.app_id == null and r.clipboard == null and r.title == null);
}
