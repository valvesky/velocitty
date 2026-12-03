//! OSC 8 hyperlink targets, interned so a cell's style names one by id.
const std = @import("std");
const Grid = @import("grid.zig");

/// OSC 8 hyperlink targets by id (1-based; 0 is "none"). A cell's style
/// carries its id in `Style.image` while `attrs.link` is set. When the table
/// is full, `intern` frees every id no cell refers to and reuses it (a dead
/// style may still name a reused id: harmless, it only carries the number).
pub const Table = struct {
    /// Entries allowed at first; doubles while collections free too little.
    pub const min_entries = 4096;
    pub const max_entries = 1 << 16;
    pub const max_bytes = 8 << 20;
    pub const max_uri = @import("uri.zig").max_len;
    /// Interns refused without collecting after a collection freed nothing.
    const cooldown_len = 256;

    /// `uris[id - 1]`; an empty slice is a free id.
    uris: std.ArrayListUnmanaged([]u8) = .empty,
    map: std.StringHashMapUnmanaged(u24) = .empty,
    free: std.ArrayListUnmanaged(u24) = .empty,
    bytes: usize = 0,
    limit: usize = min_entries,
    cooldown: u16 = 0,

    pub fn deinit(self: *Table, allocator: std.mem.Allocator) void {
        for (self.uris.items) |u| if (u.len != 0) allocator.free(u);
        self.uris.deinit(allocator);
        self.map.deinit(allocator);
        self.free.deinit(allocator);
        self.* = .{};
    }

    pub fn get(self: *const Table, id: u24) ?[]const u8 {
        if (id == 0 or id > self.uris.items.len) return null;
        const u = self.uris.items[id - 1];
        return if (u.len == 0) null else u;
    }

    pub fn live(self: *const Table) usize {
        return self.uris.items.len - self.free.items.len;
    }

    fn full(self: *const Table, len: usize) bool {
        return self.live() >= self.limit or self.bytes + len > max_bytes;
    }

    /// The id for `uri`, adding it if new. 0 when it cannot be stored (too
    /// long, control bytes, out of memory or the table full of live links).
    /// `styles` reaches the cells still in use; `keep` is one more id.
    pub fn intern(self: *Table, allocator: std.mem.Allocator, uri: []const u8, styles: *const Grid.Styles, keep: u24) u24 {
        if (uri.len == 0 or uri.len > max_uri) return 0;
        for (uri) |b| if (b < 0x20 or b == 0x7F) return 0;
        if (self.map.get(uri)) |id| return id;
        if (self.full(uri.len)) {
            // A collection walks every cell: after a fruitless one, wait.
            if (self.cooldown != 0) {
                self.cooldown -= 1;
                return 0;
            }
            self.collect(allocator, styles, keep);
            self.limit = Grid.grownLimit(self.limit, self.live(), max_entries);
            if (self.full(uri.len)) {
                self.cooldown = cooldown_len;
                return 0;
            }
        }
        const owned = allocator.dupe(u8, uri) catch return 0;
        const reuse = self.free.items.len != 0;
        const id: u24 = if (reuse) self.free.items[self.free.items.len - 1] else blk: {
            self.uris.append(allocator, &.{}) catch {
                allocator.free(owned);
                return 0;
            };
            break :blk @intCast(self.uris.items.len);
        };
        self.map.put(allocator, owned, id) catch {
            allocator.free(owned);
            if (!reuse) _ = self.uris.pop();
            return 0;
        };
        if (reuse) _ = self.free.pop();
        self.uris.items[id - 1] = owned;
        self.bytes += owned.len;
        return id;
    }

    /// Free every id no cell of either grid (screen and history) refers to.
    fn collect(self: *Table, allocator: std.mem.Allocator, styles: *const Grid.Styles, keep: u24) void {
        const n = self.uris.items.len;
        var used = std.DynamicBitSetUnmanaged.initEmpty(allocator, n + 1) catch return;
        defer used.deinit(allocator);
        used.set(@min(keep, n));
        const Mark = struct {
            used: *std.DynamicBitSetUnmanaged,
            styles: *const Grid.Styles,
            fn cell(m: @This(), c: Grid.Cell) void {
                if (c.style >= m.styles.list.items.len) return;
                const id = m.styles.get(c.style).linkId() orelse return;
                if (id < m.used.bit_length) m.used.set(id);
            }
        };
        styles.forEachCell(Mark{ .used = &used, .styles = styles }, Mark.cell);
        for (self.uris.items, 1..) |*u, id| {
            if (u.len == 0 or used.isSet(id)) continue;
            self.free.append(allocator, @intCast(id)) catch return;
            _ = self.map.remove(u.*);
            self.bytes -= u.len;
            allocator.free(u.*);
            u.* = &.{};
        }
    }
};

test "a target is stored once, and not at all with control bytes" {
    const gpa = std.testing.allocator;
    const styles = try Grid.Styles.create(gpa);
    defer styles.destroy();
    var t: Table = .{};
    defer t.deinit(gpa);
    const a = t.intern(gpa, "http://a", styles, 0);
    try std.testing.expect(a != 0);
    try std.testing.expectEqual(a, t.intern(gpa, "http://a", styles, 0));
    try std.testing.expectEqual(@as(u24, 0), t.intern(gpa, "http://\x01", styles, 0));
    try std.testing.expectEqualStrings("http://a", t.get(a).?);
}
