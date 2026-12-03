//! Mirrored circular buffer for handling input.
//! Owns byte/stream storage and a preparser for run classification and draining.

const std = @import("std");
const builtin = @import("builtin");

const assert = std.debug.assert;
const posix = std.posix;

extern fn peak_mirror_map(size: usize) ?[*]u8;
extern fn peak_mirror_unmap(ptr: [*]u8, size: usize) void;

const Preparse = @import("preparser.zig");
const Csi = @import("csiparse.zig");
const stEnd = Preparse.stringEnd;

pub const Run = Preparse.Run;
pub const Role = Preparse.Role;
pub const View = Preparse.View;

/// Receives the runs of a drain, in byte order, as a `Batch` (valid only
/// during the call). Returns the number of runs consumed: all of them, or
/// the index where `Batch.step` said to stop.
pub const Sink = struct {
    ctx: *anyopaque,
    feed: *const fn (ctx: *anyopaque, batch: *Batch) usize,
    view: *const fn (ctx: *anyopaque) View,
};

/// One drain's runs and what the ring knows about them.
pub const Batch = struct {
    ring: *CircBuffer,
    runs: []const Run,
    /// A run before the current one had obsolete painting.
    obsolete_prefix: bool = false,

    /// The bytes of a run: from the ring, or the stream buffer.
    pub fn bytes(self: *const Batch, run: Run) []const u8 {
        const src = if (run.flags.stream) self.ring.stream.items else self.ring.storage;
        return src[run.off..][0..run.len];
    }

    /// Call for each run in order before consuming it: null to stop before
    /// it (a pressure drain keeps live text as lookahead; the ring keeps
    /// this run and the rest), else whether its painting is proven obsolete.
    pub fn step(self: *Batch, index: usize) ?bool {
        const ring = self.ring;
        const run = self.runs[index];
        const ghost = ring.preparser.isSpanObsolete(index, null);
        if (ring.retain_live) {
            if (!ghost and (run.kind == .text or run.role == .lf) and
                (self.obsolete_prefix or ring.canPauseBefore(run))) return null;
            self.obsolete_prefix = self.obsolete_prefix or ghost;
        }
        return ghost;
    }

    /// A pressure drain keeping the live suffix, where long text runs may
    /// prove overwritten prefixes.
    pub fn retainsLive(self: *const Batch) bool {
        return self.ring.retain_live;
    }

    /// `CircBuffer.takeStream` for a stream run of this batch.
    pub fn takeStream(self: *const Batch, allocator: std.mem.Allocator, run: Run) ?[]u8 {
        if (!run.flags.stream) return null;
        return self.ring.takeStream(allocator, run.off, run.len);
    }

    /// Whether `query` proves a prefix of text run `index` overwritten.
    pub fn overwritten(self: *const Batch, index: usize, query: Preparse.Preparser.Overwrite) bool {
        return self.ring.preparser.isSpanObsolete(index, query);
    }

    /// The scanner's parse of the `k`-th CSI run, when it kept them all.
    pub fn csi(self: *const Batch, k: usize) ?Csi.Seq {
        const p = &self.ring.preparser;
        return if (p.csi_ok) p.csiAt(k) else null;
    }

    /// How many CSIs the scanner parsed, when it kept them all.
    pub fn csiCount(self: *const Batch) ?usize {
        const p = &self.ring.preparser;
        return if (p.csi_ok) p.csis.items.len else null;
    }
};

/// `max_stream`'s default: a longer string is discarded through its
/// terminator.
pub const default_max_stream: usize = 320 * 1024 * 1024;
/// Stream capacity kept between strings; larger buffers are freed.
const stream_keep: usize = 1024 * 1024;

const StreamState = struct {
    kind: Run.Kind,
    /// Where the open string starts in `stream`.
    base: usize,
    /// The last byte appended was ESC: `\` completes ST.
    esc: bool = false,
    discard: bool = false,
    /// `readSource` read the terminator straight into `stream`: the string is
    /// complete and the next drain emits it as a run, before the ring.
    closed: bool = false,
};

pub const CircBuffer = struct {
    pub const default_capacity = 1024 * 1024;

    allocator: std.mem.Allocator,
    storage: []u8,
    capacity: usize,
    mapped: bool,
    head: u64 = 0,
    tail: u64 = 0,
    /// `head` when an incomplete ESC/CSI/UTF-8 run was parked at the end.
    /// `pending` stays false until more bytes arrive so we do not spin.
    hold_at_head: u64 = 0,
    /// A drain fed runs since the flag was last cleared.
    fed: bool = false,
    /// Feed everything, dead or not (reference parses and debugging).
    exact: bool = false,
    /// During pressure consumption, stop before cell work still needed as
    /// lookahead. Normal frame drains and minimum reader progress consume it.
    retain_live: bool = false,
    /// Pressure hysteresis: release at least a quarter-ring before pausing,
    /// not just enough bytes to cross back under the 75% trigger.
    pause_tail: u64 = 0,
    preparser: Preparse.Preparser,
    stream: std.ArrayListUnmanaged(u8) = .empty,
    max_stream: usize = default_max_stream,
    open: ?StreamState = null,
    pub fn create(allocator: std.mem.Allocator, capacity: usize) std.mem.Allocator.Error!CircBuffer {
        assert(capacity > 0);
        assert(std.math.isPowerOfTwo(capacity));

        var preparser = try Preparse.Preparser.init(allocator);
        errdefer preparser.deinit();

        if (mapMirror(capacity)) |storage| {
            return .{
                .allocator = allocator,
                .storage = storage,
                .capacity = capacity,
                .mapped = true,
                .preparser = preparser,
            };
        }

        const storage = try allocator.alloc(u8, capacity * 2);
        return .{
            .allocator = allocator,
            .storage = storage,
            .capacity = capacity,
            .mapped = false,
            .preparser = preparser,
        };
    }

    pub fn destroy(self: *CircBuffer) void {
        if (self.mapped) {
            switch (builtin.os.tag) {
                .linux => posix.munmap(@alignCast(self.storage)),
                .macos => peak_mirror_unmap(self.storage.ptr, self.capacity),
                else => unreachable,
            }
        } else {
            self.allocator.free(self.storage);
        }
        self.preparser.deinit();
        self.stream.deinit(self.allocator);
        self.* = undefined;
    }

    pub fn pending(self: *const CircBuffer) bool {
        if (self.open) |sp| if (sp.closed) return true;
        if (self.head == self.tail) return false;
        if (self.hold_at_head != 0 and self.head == self.hold_at_head) return false;
        return true;
    }

    /// Window events to service while `readSource` waits for input:
    /// `tick(ctx)` runs whenever they wake the wait.
    pub const Pump = struct {
        ctx: *anyopaque,
        tick: *const fn (*anyopaque) void,
        /// The events arrive on a pollable descriptor, which a flood of
        /// them (pointer motion) can keep readable.
        floods: bool,
    };

    pub const ReadOptions = struct {
        /// Frames per second: an idle read returns once 1/hz has passed.
        hz: u32,
        pump: ?Pump = null,
        /// Return as soon as the first burst after an idle wait is read
        /// (continuous output stays frame-paced).
        interactive: bool = false,

        /// Read until the source runs dry, with no frame to pace.
        pub const unpaced: ReadOptions = .{ .hz = 1_000_000_000 };
    };

    /// Read from `source` (`read(dest) !usize` that may fail WouldBlock,
    /// `wait(window_events, timeout_ms)`) until a frame period passes.
    ///
    /// Bytes are never overwritten before they are consumed: under
    /// pressure (`underPressure`) `drain(sink, .pressure)` consumes complete
    /// spans, omitting only painting `preparser.isSpanObsolete` proves
    /// obsolete, so state and graphics stay ordered. Without a sink reading
    /// stops under pressure.
    pub fn readSource(self: *CircBuffer, source: anytype, options: ReadOptions, sink: ?Sink) error{Hangup}!void {
        return if (options.interactive)
            self.readSourceImpl(source, options.hz, options.pump, sink, true)
        else
            self.readSourceImpl(source, options.hz, options.pump, sink, false);
    }

    fn readSourceImpl(self: *CircBuffer, source: anytype, hz: u32, pump: ?Pump, sink: ?Sink, comptime interactive: bool) error{Hangup}!void {
        const period_ns: i128 = @divTrunc(1_000_000_000, hz);
        const start_ns = nowNs();
        var idle = false;
        var read_any = false;
        var read_after_idle = false;

        while (true) {

            // NOTE(vasco): Above 75% occupancy, consume complete runs from
            // the oldest roughly quarter-buffer, judging obsolete painting
            // with the newer runs as lookahead. Keep those newer runs queued;
            // an immediate full drain here would defeat the dead-zone trim.
            if (self.underPressure()) {
                const s = sink orelse return;

                self.drain(s, .pressure);
            }

            // A string left open by the drain takes the read directly (the
            // ring is empty then).
            const direct = self.directDest();
            const dest = direct orelse self.readDest();
            if (dest.len == 0) return;
            const n = source.read(dest) catch |err| switch (err) {
                error.WouldBlock => {
                    if (interactive and read_after_idle) return;
                    if (interactive and !read_any) idle = true;
                    const elapsed = nowNs() - start_ns;
                    if (elapsed >= period_ns) return;
                    // Never poll(0): a readable X fd plus 0ms timeout busy-loops.
                    const remaining_ns = period_ns - elapsed;
                    const timeout_ms: i32 = @intCast(@min(@max(@divTrunc(remaining_ns + 999_999, 1_000_000), 1), 1000));
                    if (pump) |p| {
                        const t0 = nowNs();
                        source.wait(true, timeout_ms);
                        p.tick(p.ctx);
                        // Motion/XI floods keep the X fd readable so poll returns
                        // immediately. Sleep on the PTY only for the rest of the
                        // frame instead of spinning at 100% CPU.
                        if (p.floods and nowNs() - t0 < 200_000) {
                            const elapsed2 = nowNs() - start_ns;
                            if (elapsed2 >= period_ns) return;
                            const rest = period_ns - elapsed2;
                            const rest_ms: i32 = @intCast(@min(@max(@divTrunc(rest + 999_999, 1_000_000), 1), 1000));
                            source.wait(false, rest_ms);
                        }
                    } else {
                        source.wait(false, timeout_ms);
                    }
                    continue;
                },
                else => return error.Hangup,
            };
            if (n == 0) return error.Hangup;
            if (interactive) read_any = true;
            if (interactive and idle) read_after_idle = true;
            if (direct != null) {
                self.streamRead(n);
                continue;
            }
            self.commitRead(n);
        }
    }

    /// Where the next read goes: all free space, from `head` on (the
    /// mirrored half makes it one slice).
    pub fn readDest(self: *CircBuffer) []u8 {
        const off: usize = @intCast(self.head & (self.capacity - 1));
        return self.storage[off..][0..self.freeSpace()];
    }

    /// Publish `n` bytes a read put into `readDest()`.
    pub fn commitRead(self: *CircBuffer, n: usize) void {
        assert(n <= self.freeSpace());
        self.syncMirror(@intCast(self.head & (self.capacity - 1)), n);
        self.head += n;
    }

    /// Spare capacity of the open string's stream buffer to read into, or null
    /// when reads go to the ring (no open string, one that is already
    /// complete or discarded, or unconsumed bytes in the ring).
    fn directDest(self: *CircBuffer) ?[]u8 {
        const sp = &(self.open orelse return null);
        if (sp.closed or sp.discard or self.head != self.tail) return null;
        const len = self.stream.items.len - sp.base;
        // One read more than fits is enough to know the string is over the cap;
        // never more than the ring holds, so the bytes after the terminator
        // always fit back into it. A read is also no larger than what the
        // string already holds (at least 4 KiB): the bytes after the
        // terminator are copied back, which must stay small next to the
        // string (a short string that merely straddles a drain).
        const room = self.max_stream -| len +| 2;
        const want = @min(@min(room, self.capacity), @max(len, 4096));
        if (self.stream.capacity - self.stream.items.len < want) {
            const grown = @min(@max(self.stream.items.len + want, self.stream.capacity *| 2), self.stream.items.len + room);
            self.stream.ensureTotalCapacityPrecise(self.allocator, grown) catch return null;
        }
        return self.stream.unusedCapacitySlice()[0..want];
    }

    /// `n` bytes were read into the spare capacity of `stream`: keep them up
    /// to the terminator (as `continueStream` does for ring bytes) and return
    /// the rest to the ring.
    fn streamRead(self: *CircBuffer, n: usize) void {
        const sp = &self.open.?;
        const at = self.stream.items.len;
        const new = self.stream.unusedCapacitySlice()[0..n];
        const end: ?usize = if (sp.esc and new[0] == '\\') 1 else stEnd(new, 0);
        const take = end orelse n;
        sp.esc = end == null and new[n - 1] == 0x1B;
        if (at - sp.base + take > self.max_stream) {
            sp.discard = true;
            self.stream.shrinkRetainingCapacity(sp.base);
        } else {
            self.stream.items.len = at + take;
        }
        const e = end orelse return;
        if (sp.discard) self.open = null else sp.closed = true;
        // `new` is still intact past `take`: back into the (empty) ring.
        const rest = new[e..];
        if (rest.len == 0) return;
        const off: usize = @intCast(self.head & (self.capacity - 1));
        @memcpy(self.storage[off..][0..rest.len], rest);
        self.syncMirror(off, rest.len);
        self.head += rest.len;
    }

    /// Take the stream buffer itself, for the consumer of the run at
    /// `off..off + len` in it (during `Sink.feed`). Only a run that ends the
    /// buffer, longer than half a ring (smaller strings are cheaper to copy
    /// than to keep a buffer for), with no string open behind it. The
    /// caller owns the whole returned allocation, which holds the run at
    /// `off` (free it with the `allocator` given, which must be the one the
    /// ring uses), and no slice into the stream may be used afterwards.
    pub fn takeStream(self: *CircBuffer, allocator: std.mem.Allocator, off: usize, len: usize) ?[]u8 {
        if (self.open != null or len < self.capacity / 2) return null;
        if (off + len != self.stream.items.len) return null;
        if (allocator.ptr != self.allocator.ptr or allocator.vtable != self.allocator.vtable) return null;
        var buf = self.stream.allocatedSlice();
        self.stream = .empty;
        // Give back growth slack when it is cheap (realloc in place).
        if (buf.len - (off + len) > buf.len / 8) {
            if (allocator.remap(buf, off + len)) |small| buf = small;
        }
        return buf;
    }

    fn syncMirror(self: *CircBuffer, off: usize, n: usize) void {
        if (self.mapped or n == 0) return;
        const cap = self.capacity;
        const a = self.storage;
        const first = @min(n, cap - off);
        if (first != 0) {
            @memcpy(a[off + cap ..][0..first], a[off..][0..first]);
        }
        const rest = n - first;
        if (rest != 0) {
            @memcpy(a[0..rest], a[cap..][0..rest]);
        }
    }

    pub const Drain = enum {
        /// The ring filled up: drop output proven obsolete and keep the live
        /// suffix as lookahead.
        pressure,
        /// Before drawing: feed everything.
        frame,
    };

    /// Metadata is a bounded, reused workset in both kinds of drain.
    /// Unprovable input still makes progress rather than filling the ring.
    pub fn drain(self: *CircBuffer, sink: Sink, kind: Drain) void {
        assert(self.tail <= self.head);
        self.retain_live = kind == .pressure and !self.exact and self.underPressure();
        self.pause_tail = self.tail + self.capacity / 4;
        defer {
            self.retain_live = false;
            self.pause_tail = 0;
        }
        while (self.pending()) {
            const result = self.scan(sink.view(sink.ctx), kind);
            const runs = self.preparser.runs.items;
            if (runs.len != 0) {
                var batch: Batch = .{ .ring = self, .runs = runs };
                const consumed = sink.feed(sink.ctx, &batch);
                assert(consumed <= runs.len);
                self.fed = self.fed or consumed != 0;
                if (consumed < runs.len) {
                    assert(self.retain_live);
                    const next = runs[consumed];
                    assert(!next.flags.stream);
                    const start: usize = @intCast(self.tail & (self.capacity - 1));
                    self.tail += (@as(usize, next.off) -% start) & (self.capacity - 1);
                    self.hold_at_head = 0;
                    self.tidyStream();
                    if (consumed == 0) {
                        assert(!self.underPressure());
                        return;
                    }
                    if (!result.retry and !self.underPressure()) return;
                    // Reframe only the retained bytes, against the VT's now
                    // current view. Their storage has not moved or been freed.
                    continue;
                }
            }
            // Do not stream out a future string until every preceding run
            // was consumed. Otherwise a retained live suffix would be fed
            // back as continuation bytes of that later string.
            if (result.stream) |run| self.openStream(self.storage[run.off..][0..run.len], run.kind);
            self.tail = self.head - result.held;
            self.hold_at_head = if (result.held != 0 and !result.retry) self.head else 0;
            self.tidyStream();
            if (!result.retry) return;
        }
    }

    /// Scheduling only: can the consumer stop before this ring-backed span
    /// after releasing a quarter-ring? Unprovable cell work before that point
    /// is consumed normally in the same pass. This hysteresis avoids repeated
    /// lookahead scans on each small PTY read just above the pressure trigger.
    fn canPauseBefore(self: *const CircBuffer, run: Run) bool {
        assert(!run.flags.stream);
        const start: usize = @intCast(self.tail & (self.capacity - 1));
        const before = (@as(usize, run.off) -% start) & (self.capacity - 1);
        return self.tail + @as(u64, before) >= self.pause_tail;
    }

    /// Less than a quarter of the ring is free: reads drain before going on.
    pub fn underPressure(self: *const CircBuffer) bool {
        return self.freeSpace() < self.capacity / 4;
    }

    pub fn freeSpace(self: *const CircBuffer) usize {
        return @intCast(self.capacity - (self.head - self.tail));
    }

    /// Write `src` (it must fit: `freeSpace`) as a read would, without draining.
    pub fn append(self: *CircBuffer, src: []const u8) void {
        assert(src.len <= self.freeSpace());
        @memcpy(self.readDest()[0..src.len], src);
        self.commitRead(src.len);
    }

    /// Deliver `bytes` the way PTY reads do: write what fits, drain under
    /// pressure, then drain the rest as a frame would.
    pub fn feedAll(self: *CircBuffer, sink: Sink, bytes: []const u8) void {
        var rest = bytes;
        while (rest.len != 0) {
            if (self.freeSpace() == 0) self.drain(sink, .pressure);
            const n = @min(self.freeSpace(), rest.len);
            self.append(rest[0..n]);
            rest = rest[n..];
            if (self.underPressure()) self.drain(sink, .pressure);
        }
        self.drain(sink, .frame);
    }

    fn tidyStream(self: *CircBuffer) void {
        if (self.open == null) {
            if (self.stream.capacity > stream_keep) self.stream.clearAndFree(self.allocator) else self.stream.clearRetainingCapacity();
        } else {
            // Strings completed by this drain were fed; only the open one
            // stays, at the start of the buffer, before it grows by reads.
            self.compactStream();
        }
    }

    /// Move the open string to the start of `stream`.
    fn compactStream(self: *CircBuffer) void {
        const st = &(self.open orelse return);
        if (st.base == 0) return;
        const rest = self.stream.items[st.base..];
        @memmove(self.stream.items[0..rest.len], rest);
        self.stream.shrinkRetainingCapacity(rest.len);
        st.base = 0;
    }

    /// Frame input, completing any earlier stream string before ring spans.
    fn scan(self: *CircBuffer, view: View, kind: Drain) Preparse.Result {
        const to_read: u32 = @intCast(self.head - self.tail);
        const start: u32 = @intCast(self.tail & (self.capacity - 1));
        const slice = self.storage[start..][0..to_read];
        const previous: StreamResult = if (self.open != null) self.continueStream(slice) else .{};
        // Continuation bytes are now owned by stream storage (or discarded),
        // even if consumption stops before the first remaining ring span.
        self.tail += previous.consumed;
        return self.preparser.prepare(slice[previous.consumed..], start + previous.consumed, view, kind == .pressure and !self.exact, previous.initial);
    }

    const StreamResult = struct {
        consumed: u32 = 0,
        initial: ?Preparse.Initial = null,
    };

    /// Append through the terminator; return consumed bytes and, if complete,
    /// a borrowed stream run for the preparser to classify before ring input.
    fn continueStream(self: *CircBuffer, slice: []const u8) StreamResult {
        const sp = &self.open.?;
        if (sp.closed) {
            // Read directly into `stream`; the terminator is already in.
            return .{ .initial = self.finishStream() };
        }
        const end: ?usize = if (sp.esc and slice.len != 0 and slice[0] == '\\') 1 else stEnd(slice, 0);
        const take = end orelse slice.len;
        sp.esc = end == null and slice.len != 0 and slice[slice.len - 1] == 0x1B;
        self.appendStream(slice[0..take]);
        if (end == null) return .{ .consumed = @intCast(slice.len) };
        return .{ .consumed = @intCast(take), .initial = self.finishStream() };
    }

    /// The open string is complete: its run is the tag, pointing into `stream`.
    fn finishStream(self: *CircBuffer) ?Preparse.Initial {
        const done = self.open.?;
        self.open = null;
        if (done.discard) return null;
        const bytes = self.stream.items[done.base..];
        return .{ .run = .{ .kind = done.kind, .flags = .{ .stream = true }, .off = @intCast(done.base), .len = @intCast(bytes.len) }, .bytes = bytes };
    }

    fn openStream(self: *CircBuffer, bytes: []const u8, kind: Run.Kind) void {
        self.open = .{ .kind = kind, .base = self.stream.items.len };
        self.open.?.esc = bytes[bytes.len - 1] == 0x1B;
        self.appendStream(bytes);
    }

    fn appendStream(self: *CircBuffer, bytes: []const u8) void {
        const sp = &self.open.?;
        if (sp.discard) return;
        if (self.stream.items.len - sp.base + bytes.len > self.max_stream) {
            sp.discard = true;
            self.stream.shrinkRetainingCapacity(sp.base);
            return;
        }
        self.stream.appendSlice(self.allocator, bytes) catch {
            sp.discard = true;
            self.stream.shrinkRetainingCapacity(sp.base);
        };
    }

    fn mapMirror(size: usize) ?[]u8 {
        if (builtin.os.tag == .macos) {
            const ptr = peak_mirror_map(size) orelse return null;
            return ptr[0 .. size * 2];
        }
        if (builtin.os.tag != .linux) return null;
        if (size == 0 or size % std.heap.pageSize() != 0) return null;
        const fd = posix.memfd_create("zt-ring", 0) catch return null;
        defer _ = std.os.linux.close(fd);
        if (std.os.linux.errno(std.os.linux.ftruncate(fd, @intCast(size))) != .SUCCESS) return null;
        const reserved = posix.mmap(
            null,
            size * 2,
            .{},
            .{ .TYPE = .PRIVATE, .ANONYMOUS = true },
            -1,
            0,
        ) catch return null;
        const half: [*]align(std.heap.page_size_min) u8 = @ptrCast(reserved.ptr);
        _ = posix.mmap(
            half,
            size,
            .{ .READ = true, .WRITE = true },
            .{ .TYPE = .SHARED, .FIXED = true },
            fd,
            0,
        ) catch {
            posix.munmap(reserved);
            return null;
        };
        const rest: [*]align(std.heap.page_size_min) u8 = @alignCast(half + size);
        _ = posix.mmap(
            rest,
            size,
            .{ .READ = true, .WRITE = true },
            .{ .TYPE = .SHARED, .FIXED = true },
            fd,
            0,
        ) catch {
            posix.munmap(reserved);
            return null;
        };
        return reserved;
    }
};

fn nowNs() i128 {
    return @intCast(std.Io.Timestamp.now(std.Io.Threaded.global_single_threaded.io(), .awake).nanoseconds);
}

// ------------------------------------------------------------------ tests

/// Records the runs a drain feeds and the bytes it paints (ghost text is
/// fed but paints nothing).
const TestSink = struct {
    gpa: std.mem.Allocator,
    view_: View,
    bytes: std.ArrayListUnmanaged(u8) = .empty,
    runs: std.ArrayListUnmanaged(Run) = .empty,
    /// Per run: proven obsolete (`Batch.step`).
    ghosts: std.ArrayListUnmanaged(bool) = .empty,

    fn deinit(self: *TestSink) void {
        self.bytes.deinit(self.gpa);
        self.runs.deinit(self.gpa);
        self.ghosts.deinit(self.gpa);
    }
    fn sink(self: *TestSink) Sink {
        return .{ .ctx = self, .feed = feed, .view = view };
    }
    fn feed(ctx: *anyopaque, batch: *Batch) usize {
        const self: *TestSink = @ptrCast(@alignCast(ctx));
        for (batch.runs, 0..) |r, index| {
            const ghost = batch.step(index) orelse return index;
            if (!(ghost and r.kind == .text)) self.bytes.appendSlice(self.gpa, batch.bytes(r)) catch unreachable;
            self.runs.append(self.gpa, r) catch unreachable;
            self.ghosts.append(self.gpa, ghost) catch unreachable;
        }
        return batch.runs.len;
    }
    fn view(ctx: *anyopaque) View {
        const self: *TestSink = @ptrCast(@alignCast(ctx));
        return self.view_;
    }
};

test "test input wraps in an allocator-backed ring" {
    const gpa = std.testing.allocator;
    const cap = 16;
    var buf: CircBuffer = .{
        .allocator = gpa,
        .storage = try gpa.alloc(u8, cap * 2),
        .capacity = cap,
        .mapped = false,
        .preparser = try Preparse.Preparser.init(gpa),
    };
    defer buf.destroy();
    const bytes = "0123456789abcdef";
    for (0..cap) |off| {
        for (1..cap + 1) |len| {
            @memset(buf.storage, 0);
            buf.head = off;
            buf.tail = off;
            buf.append(bytes[0..len]);
            try std.testing.expectEqual(off + len, buf.head);
            try std.testing.expectEqualStrings(bytes[0..len], buf.storage[off..][0..len]);
            for (bytes[0..len], 0..) |byte, i| {
                const at = (off + i) & (cap - 1);
                try std.testing.expectEqual(byte, buf.storage[at]);
                try std.testing.expectEqual(byte, buf.storage[at + cap]);
            }
        }
    }
}

test "framing defers obsolescence to span consumption" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 4096);
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 2, .alt = false } };
    defer ts.deinit();
    const bytes = "a\x1b[31mb\x1b[32mc\x1b[33md\x1b[34me\x1b[35mf\x1b[36mg\x1b[37mh\x1b[0mi\x1b[2JX";
    buf.append(bytes);
    _ = buf.scan(ts.view_, .pressure);
    try std.testing.expect(!buf.preparser.visibility_ready);
    try std.testing.expectEqual(@as(usize, 0), ts.bytes.items.len);
    const sink = ts.sink();
    var batch: Batch = .{ .ring = &buf, .runs = buf.preparser.runs.items };
    _ = sink.feed(sink.ctx, &batch);
    try std.testing.expect(buf.preparser.visibility_ready);
    try std.testing.expect(std.mem.indexOf(u8, ts.bytes.items, "a") == null);
    try std.testing.expect(std.mem.endsWith(u8, ts.bytes.items, "\x1b[2JX"));
    try std.testing.expectEqual(@as(usize, 9), std.mem.count(u8, ts.bytes.items, "\x1b["));
}

test "held input and open stream strings survive until complete spans can be consumed" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 4096);
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    buf.append("A\x1b[3");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expect(!buf.pending());
    buf.append("1mB");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings("A\x1b[31mB", ts.bytes.items);
    buf.append("\x1b]0;open");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expect(buf.open != null);
    buf.append("\x07END");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expect(buf.open == null);
    try std.testing.expectEqualStrings("A\x1b[31mB\x1b]0;open\x07END", ts.bytes.items);
}

test "exact consumption writes all text and obsolete checks retain visible text" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 4096);
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    const cleared = "a\x1b[31mb\x1b[2JX";
    buf.exact = true;
    buf.append(cleared);
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings(cleared, ts.bytes.items);
    ts.bytes.clearRetainingCapacity();
    buf.exact = false;
    buf.append(cleared);
    buf.drain(ts.sink(), .frame); // Normal frame consumption keeps all writes.
    try std.testing.expectEqualStrings(cleared, ts.bytes.items);
    try std.testing.expect(!buf.preparser.visibility_ready);
    ts.bytes.clearRetainingCapacity();
    const visible = "a\x1b[31mb\x1b[32mc";
    buf.append(visible);
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings(visible, ts.bytes.items);
}

test "metadata allocation failure never drops runs during pressure consumption" {
    const gpa = std.testing.allocator;
    var failing = std.testing.FailingAllocator.init(gpa, .{});
    var buf = try CircBuffer.create(failing.allocator(), 4096);
    defer buf.destroy();
    buf.exact = true;
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    failing.fail_index = failing.alloc_index;
    var input: [4096]u8 = undefined;
    @memset(&input, '\n');
    buf.append(&input);
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings(&input, ts.bytes.items);
    try std.testing.expectEqual(buf.head, buf.tail);
}

test "run stays small" {
    try std.testing.expectEqual(@as(usize, 12), @sizeOf(Run));
}

test "text that scrolls off is fed as ghost text" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, std.heap.pageSize());
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 3, .alt = false } };
    defer ts.deinit();
    // Four LFs could leave a line on a 3-row screen (from the top row they
    // scroll only twice); 2 * 3 - 1 = 5 scroll everything out.
    buf.append("a\r\nb\r\nc\r\nd\r\ne");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings("a\r\nb\r\nc\r\nd\r\ne", ts.bytes.items);
    ts.bytes.clearRetainingCapacity();
    ts.runs.clearRetainingCapacity();
    ts.ghosts.clearRetainingCapacity();
    buf.append("a\r\nb\r\nc\r\nd\r\ne\r\nf\r\ng");
    buf.drain(ts.sink(), .pressure);
    // a and b only move the cursor; every LF is still fed.
    try std.testing.expectEqualStrings("\n\nc\r\nd\r\ne\r\nf\r\ng", ts.bytes.items);
    try std.testing.expect(ts.ghosts.items[0]);
    try std.testing.expect(!ts.ghosts.items[ts.ghosts.items.len - 1]);
    try std.testing.expect(!buf.pending());
}

fn drainAll(buf: *CircBuffer, ts: *TestSink, bytes: []const u8) void {
    var off: usize = 0;
    while (off < bytes.len) {
        const n = @min(buf.freeSpace(), bytes.len - off);
        buf.append(bytes[off..][0..n]);
        off += n;
        if (buf.underPressure()) buf.drain(ts.sink(), .pressure);
    }
    buf.drain(ts.sink(), .pressure);
}

fn lines(gpa: std.mem.Allocator, n: usize) ![]u8 {
    var out: std.ArrayListUnmanaged(u8) = .empty;
    for (0..n) |i| try out.print(gpa, "line {d}\r\n", .{i});
    return out.toOwnedSlice(gpa);
}

test "a dead region feeds every run but text" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, std.heap.pageSize());
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 2, .alt = false } };
    defer ts.deinit();
    buf.append("\x1b[?2004hA\r\n\x1b[cB\x1b[1mC\x1b[?2004l\x1b]2;one\x07\x1b]2;two\x07D\r\nE\r\nF\r\nG");
    buf.drain(ts.sink(), .pressure);
    const got = ts.bytes.items;
    // Text before the cut paints nothing; every escape is still parsed.
    try std.testing.expect(std.mem.indexOfScalar(u8, got, 'A') == null);
    try std.testing.expect(std.mem.indexOfScalar(u8, got, 'D') == null);
    for ([_][]const u8{ "\x1b[?2004h", "\x1b[c", "\x1b[1m", "\x1b[?2004l", "one", "two" }) |want| {
        try std.testing.expect(std.mem.indexOf(u8, got, want) != null);
    }
    try std.testing.expect(std.mem.endsWith(u8, got, "\nE\r\nF\r\nG"));
}

test "clear is a barrier; upward motion keeps earlier lines" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, std.heap.pageSize());
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 2, .alt = false } };
    defer ts.deinit();
    buf.append("old\r\nold\x1b[H\x1b[2Jnew");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings("\n\x1b[H\x1b[2Jnew", ts.bytes.items);

    ts.bytes.clearRetainingCapacity();
    buf.append("a\r\nb\r\nc\x1b[3Ad");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings("a\r\nb\r\nc\x1b[3Ad", ts.bytes.items);

    // ED 3 only clears the scrollback; under DECOM home is the region's top.
    for ([_][]const u8{ "keep\x1b[3J", "keep\x1b[2;3r\x1b[?6h\x1b[H\x1b[J\x1b[?6l" }) |in| {
        ts.bytes.clearRetainingCapacity();
        buf.append(in);
        buf.drain(ts.sink(), .pressure);
        try std.testing.expectEqualStrings(in, ts.bytes.items);
    }
}

test "only entering 1049 from the primary screen clears the alt screen" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, std.heap.pageSize());
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 2, .alt = false } };
    defer ts.deinit();
    // Leaving keeps the alt screen; 47 and 1047 never clear it.
    for ([_][]const u8{ "prompt\x1b[?1049hTUI\x1b[?1049lback", "\x1b[?1049hA\x1b[?1049l\x1b[?47hB\x1b[?47l", "\x1b[?1047hA\x1b[?1047l\x1b[?1047hB\x1b[?1047l" }) |in| {
        ts.bytes.clearRetainingCapacity();
        buf.append(in);
        buf.drain(ts.sink(), .pressure);
        try std.testing.expectEqualStrings(in, ts.bytes.items);
    }
    ts.bytes.clearRetainingCapacity();
    buf.append("\x1b[?1049hA\x1b[?1049l\x1b[?1049hB");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings("\x1b[?1049h\x1b[?1049l\x1b[?1049hB", ts.bytes.items);
}

test "strings longer than the ring arrive whole through the stream buffer" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, std.heap.pageSize());
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    var osc: std.ArrayListUnmanaged(u8) = .empty;
    defer osc.deinit(gpa);
    try osc.appendSlice(gpa, "\x1b]52;c;");
    try osc.appendNTimes(gpa, 'Q', 5 * std.heap.pageSize());
    try osc.appendSlice(gpa, "\x1b\\after");
    drainAll(&buf, &ts, osc.items);
    try std.testing.expectEqualStrings(osc.items, ts.bytes.items);
    var streamed = false;
    for (ts.runs.items) |r| streamed = streamed or r.flags.stream;
    try std.testing.expect(streamed);
    // Idle stream memory is released.
    try std.testing.expect(buf.open == null);
}

/// Test sources for `readSource`.
pub const testing = struct {
    /// Reads `data` in uneven pieces (never across a `cuts` offset) and
    /// counts the reads that went straight into the stream buffer, outside
    /// `ring`.
    pub const PieceSource = struct {
        data: []const u8,
        cuts: []const usize = &.{},
        ring: []const u8,
        pos: usize = 0,
        step: usize = 0,
        direct: usize = 0,

        pub fn read(self: *@This(), dest: []u8) error{ WouldBlock, Unused }!usize {
            if (self.pos >= self.data.len) return error.WouldBlock;
            const sizes = [_]usize{ 1, 7, 4093, 13, 509, 3001, 65 };
            var n = @min(@min(dest.len, self.data.len - self.pos), sizes[self.step % sizes.len]);
            self.step += 1;
            for (self.cuts) |c| if (c > self.pos and c < self.pos + n) {
                n = c - self.pos;
            };
            const d = @intFromPtr(dest.ptr);
            const r = @intFromPtr(self.ring.ptr);
            if (d < r or d >= r + self.ring.len) self.direct += 1;
            @memcpy(dest[0..n], self.data[self.pos..][0..n]);
            self.pos += n;
            return n;
        }

        pub fn wait(self: *@This(), window_events: bool, timeout_ms: c_int) void {
            _ = self;
            _ = window_events;
            _ = timeout_ms;
        }
    };
};
const PieceSource = testing.PieceSource;

fn expectSameRuns(a: []const Run, b: []const Run) !void {
    try std.testing.expectEqual(a.len, b.len);
    for (a, b) |x, y| {
        try std.testing.expectEqual(x.kind, y.kind);
        try std.testing.expectEqual(x.role, y.role);
        try std.testing.expectEqual(x.flags, y.flags);
        try std.testing.expectEqual(x.len, y.len);
    }
}

test "interactive source flushes the first burst after an idle wait" {
    const Source = struct {
        step: u8 = 0,
        waits: u32 = 0,

        pub fn read(s: *@This(), dest: []u8) error{ WouldBlock, Hangup }!usize {
            if (s.step != 1) return error.WouldBlock;
            s.step = 2;
            @memcpy(dest[0..5], "hello");
            return 5;
        }

        pub fn wait(s: *@This(), _: bool, _: c_int) void {
            s.waits += 1;
            s.step = 1;
        }
    };
    var buffer = try CircBuffer.create(std.testing.allocator, 1024);
    defer buffer.destroy();
    var source: Source = .{};
    try buffer.readSource(&source, .{ .hz = 1, .interactive = true }, null);
    try std.testing.expectEqual(@as(u32, 1), source.waits);
    try std.testing.expectEqualStrings("hello", buffer.storage[0..5]);
    try std.testing.expect(buffer.pending());
}

test "interactive source keeps already active output frame-paced" {
    const Source = struct {
        step: u8 = 0,
        waits: u32 = 0,
        until: i128,

        pub fn read(s: *@This(), dest: []u8) error{ WouldBlock, Hangup }!usize {
            if (s.step != 0 and s.step != 2) return error.WouldBlock;
            dest[0] = if (s.step == 0) 'a' else 'b';
            s.step += 1;
            return 1;
        }

        pub fn wait(s: *@This(), _: bool, _: c_int) void {
            s.waits += 1;
            if (s.step == 1) {
                s.step = 2;
            } else {
                while (nowNs() < s.until) std.atomic.spinLoopHint();
            }
        }
    };
    var buffer = try CircBuffer.create(std.testing.allocator, 1024);
    defer buffer.destroy();
    var source: Source = .{ .until = nowNs() + 60_000_000 };
    try buffer.readSource(&source, .{ .hz = 20, .interactive = true }, null);
    try std.testing.expect(source.waits >= 2);
    try std.testing.expectEqualStrings("ab", buffer.storage[0..2]);
}

test "readSource pressure leaves the final input for normal span consumption" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 4096);
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    var input: [8315]u8 = undefined;
    @memset(&input, 'x');
    var src = PieceSource{ .data = &input, .cuts = &.{}, .ring = buf.storage };
    try buf.readSource(&src, .unpaced, ts.sink());
    try std.testing.expectEqual(input.len, src.pos);
    try std.testing.expect(buf.preparser.prune);
    const remaining = buf.head - buf.tail;
    try std.testing.expect(remaining > 0 and remaining <= buf.capacity - buf.capacity / 4);
    try std.testing.expectEqual(@as(u64, input.len), ts.bytes.items.len + remaining);
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings(&input, ts.bytes.items);
    try std.testing.expectEqual(buf.head, buf.tail);
}

test "readSource reads open strings straight into the stream buffer" {
    const gpa = std.testing.allocator;
    var ref = try CircBuffer.create(gpa, std.heap.pageSize());
    defer ref.destroy();
    var buf = try CircBuffer.create(gpa, std.heap.pageSize());
    defer buf.destroy();
    var ts_ref = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts_ref.deinit();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();

    var input: std.ArrayListUnmanaged(u8) = .empty;
    defer input.deinit(gpa);
    var cuts: std.ArrayListUnmanaged(usize) = .empty;
    defer cuts.deinit(gpa);
    try input.appendSlice(gpa, "head\r\n\x1b]0;small\x07");
    // ST split between its ESC and its backslash.
    try input.appendSlice(gpa, "\x1b_Gq=2;");
    try input.appendNTimes(gpa, 'Q', 5 * std.heap.pageSize() + 123);
    try cuts.append(gpa, input.items.len + 1);
    try input.appendSlice(gpa, "\x1b\\after one\r\n");
    // BEL-terminated OSC, then an ESC that is not an ST.
    try input.appendSlice(gpa, "\x1b]52;c;");
    try input.appendNTimes(gpa, 'R', 3 * std.heap.pageSize());
    try input.appendSlice(gpa, "\x07after two");
    // Terminator right at the end of a read, and a string with no more data.
    try input.appendSlice(gpa, "\x1bPq");
    try input.appendNTimes(gpa, '~', 2 * std.heap.pageSize());
    try cuts.append(gpa, input.items.len + 2);
    try input.appendSlice(gpa, "\x1b\\tail");

    drainAll(&ref, &ts_ref, input.items);
    var src = PieceSource{ .data = input.items, .cuts = cuts.items, .ring = buf.storage };
    while (src.pos < input.items.len) try buf.readSource(&src, .unpaced, ts.sink());
    buf.drain(ts.sink(), .pressure);

    try std.testing.expectEqualStrings(input.items, ts.bytes.items);
    try std.testing.expectEqualStrings(ts_ref.bytes.items, ts.bytes.items);
    try expectSameRuns(ts_ref.runs.items, ts.runs.items);
    try std.testing.expectEqualSlices(bool, ts_ref.ghosts.items, ts.ghosts.items);
    // The bulk of the strings went straight to the stream buffer.
    try std.testing.expect(src.direct > 4);
    try std.testing.expect(buf.open == null);
}

test "readSource: stream over the cap is discarded, also when read directly" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 64 * 1024);
    defer buf.destroy();
    buf.max_stream = 1024 * 1024;
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    const big = try gpa.alloc(u8, buf.max_stream + 100_000);
    defer gpa.free(big);
    @memset(big, 'Q');
    @memcpy(big[0..4], "\x1bPq#");
    @memcpy(big[big.len - 6 ..], "\x1b\\done");
    var src = PieceSource{ .data = big, .ring = buf.storage };
    while (src.pos < big.len) try buf.readSource(&src, .unpaced, ts.sink());
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings("done", ts.bytes.items);
    try std.testing.expect(buf.open == null);
    try std.testing.expect(buf.stream.capacity <= stream_keep);
}

test "takeStream hands over a buffer that ends in the run, once" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, std.heap.pageSize());
    defer buf.destroy();
    const Taker = struct {
        taken: ?[]u8 = null,
        off: usize = 0,
        len: usize = 0,
        gpa: std.mem.Allocator,
        fn sink(self: *@This()) Sink {
            return .{ .ctx = self, .feed = feed, .view = view };
        }
        fn feed(ctx: *anyopaque, batch: *Batch) usize {
            const self: *@This() = @ptrCast(@alignCast(ctx));
            for (batch.runs) |r| if (r.flags.stream) {
                self.off = r.off;
                self.len = r.len;
                self.taken = batch.takeStream(self.gpa, r);
                // Nothing is left to take.
                std.debug.assert(batch.takeStream(self.gpa, r) == null);
            };
            return batch.runs.len;
        }
        fn view(ctx: *anyopaque) View {
            _ = ctx;
            return .{ .rows = 4, .alt = false };
        }
    };
    var tk = Taker{ .gpa = gpa };
    var input: std.ArrayListUnmanaged(u8) = .empty;
    defer input.deinit(gpa);
    try input.appendSlice(gpa, "\x1b_Gq=2;");
    try input.appendNTimes(gpa, 'Q', 4 * std.heap.pageSize());
    try input.appendSlice(gpa, "\x1b\\");
    var src = PieceSource{ .data = input.items, .ring = buf.storage };
    while (src.pos < input.items.len) try buf.readSource(&src, .unpaced, tk.sink());
    buf.drain(tk.sink(), .pressure);
    const taken = tk.taken orelse return error.NotTaken;
    defer gpa.free(taken);
    try std.testing.expectEqualStrings(input.items, taken[tk.off..][0..tk.len]);
    try std.testing.expectEqual(@as(usize, 0), buf.stream.capacity);
}

test "stream over the cap is discarded through its terminator" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 64 * 1024);
    defer buf.destroy();
    buf.max_stream = 4 * 1024 * 1024;
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    const big = try gpa.alloc(u8, buf.max_stream + 1024);
    defer gpa.free(big);
    @memset(big, 'Q');
    @memcpy(big[0..4], "\x1bPq#");
    @memcpy(big[big.len - 6 ..], "\x1b\\done");
    drainAll(&buf, &ts, big);
    try std.testing.expectEqualStrings("done", ts.bytes.items);
    try std.testing.expect(buf.stream.capacity <= stream_keep);
}

test "incomplete CSI and UTF-8 are held until the rest arrives" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, std.heap.pageSize());
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    buf.append("x\x1b[3");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings("x", ts.bytes.items);
    try std.testing.expect(!buf.pending());
    buf.append("1my\xc3");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings("x\x1b[31my", ts.bytes.items);
    buf.append("\xa9");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqualStrings("x\x1b[31my\xc3\xa9", ts.bytes.items);
}

test "dead kitty transfers are fed" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, std.heap.pageSize());
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 2, .alt = false } };
    defer ts.deinit();
    // A dead placement still moves the cursor, replaces ids and is freed
    // with its line, so every graphics command reaches the VT.
    const in = "\x1b_Ga=T,i=5,m=1;AAAA\x1b\\\x1b_Ga=q,i=6;AAAA\x1b\\\x1b_Gm=0;AAAA\x1b\\" ++
        "\x1b_Ga=T,i=9;AAAA\x1b\\\x1b_Ga=T;AAAA\x1b\\\r\n\r\n\r\n\x1b_Ga=t,i=9;BBBB\x1b\\";
    buf.append(in);
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqual(@as(usize, 6), std.mem.count(u8, ts.bytes.items, "\x1b_G"));
}

test "text pruning always applies SGRs in order including before resets and pen readers" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, std.heap.pageSize());
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 2, .alt = false } };
    defer ts.deinit();
    buf.append("\x1b[1m\x1b[31m\x1b[0m\x1b[32mA\r\nB\r\nC\r\nD");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expect(std.mem.startsWith(u8, ts.bytes.items, "\x1b[1m\x1b[31m\x1b[0m\x1b[32m"));

    ts.bytes.clearRetainingCapacity();
    buf.append("\x1b[1m\x1b[31m\x1b7\x1b[m\x1b[32mA\r\nB\r\nC\r\nD");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expect(std.mem.startsWith(u8, ts.bytes.items, "\x1b[1m\x1b[31m\x1b7\x1b[m\x1b[32m"));
}

test "the scanner's CSI parse is what the VT applies" {
    var buf = try CircBuffer.create(std.testing.allocator, 4096);
    defer buf.destroy();
    // Bytes a CSI cannot hold make the VT ignore it: not a clear.
    buf.append("\x1b[2\x01Jx\x1b[2J\x1b[38:2:1:2:3;1m\x1b[1;2");
    const result = buf.scan(.{ .rows = 4, .alt = false }, .pressure);
    try std.testing.expectEqual(@as(u32, 5), result.held);
    const runs = buf.preparser.runs.items;
    try std.testing.expectEqual(@as(usize, 4), runs.len);
    try std.testing.expectEqual(Role.other, runs[0].role);
    try std.testing.expectEqual(Role.barrier, runs[2].role);
    try std.testing.expectEqual(Role.other, runs[3].role);
    try std.testing.expectEqual(@as(usize, 3), buf.preparser.csis.items.len);
    try std.testing.expectEqual(@as(u8, 0), buf.preparser.csiAt(0).final);
    try std.testing.expectEqual(@as(u8, 'J'), buf.preparser.csiAt(1).final);
    try std.testing.expectEqual(@as(u32, 2), buf.preparser.csiAt(1).value(0));
    const sgr = buf.preparser.csiAt(2);
    try std.testing.expectEqual(@as(usize, 2), sgr.params.len);
    try std.testing.expectEqualSlices(u32, &.{ 2, 1, 2, 3 }, sgr.subsOf(sgr.params[0]));
    try std.testing.expectEqual(@as(u32, 1), sgr.value(1));
}

test "cached long CSI sequences preserve the last retained parameter" {
    var buf = try CircBuffer.create(std.testing.allocator, 32768);
    defer buf.destroy();
    const params = comptime blk: {
        var text: []const u8 = "";
        for (0..31) |_| text = text ++ "1;";
        break :blk text;
    };
    const seq = "\x1b[" ++ params ++ "4;7;9:5:6;31m";
    for (0..100) |_| buf.append(seq);
    buf.append("\x1b[31m");
    const result = buf.scan(.{ .rows = 4, .alt = false }, .frame);
    try std.testing.expectEqual(@as(u32, 0), result.held);
    try std.testing.expectEqual(@as(usize, 101), buf.preparser.csis.items.len);
    for (0..100) |i| {
        const parsed = buf.preparser.csiAt(i);
        try std.testing.expectEqual(@as(usize, 32), parsed.params.len);
        try std.testing.expectEqual(@as(u32, 4), parsed.value(31));
        try std.testing.expectEqual(@as(usize, 0), parsed.subs.len);
    }
    try std.testing.expectEqual(@as(u32, 31), buf.preparser.csiAt(100).value(0));
}

test "pressure retains live lookahead across reads instead of painting each suffix" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 4096);
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    var input: [3900]u8 = undefined;
    for (0..650) |i| @memcpy(input[i * 6 ..][0..6], "line\r\n");
    buf.append(&input);
    buf.drain(ts.sink(), .pressure);
    try std.testing.expect(buf.pending());
    try std.testing.expect(!buf.retain_live);
    try std.testing.expect(buf.head - buf.tail > 0 and buf.head - buf.tail <= 48);
    const at: usize = @intCast(buf.tail & (buf.capacity - 1));
    const saved = try gpa.dupe(u8, buf.storage[at..][0..@intCast(buf.head - buf.tail)]);
    defer gpa.free(saved);
    for (0..650) |i| @memcpy(input[i * 6 ..][0..6], "next\r\n");
    buf.append(&input);
    try std.testing.expectEqualStrings(saved, buf.storage[at..][0..saved.len]);
    buf.drain(ts.sink(), .pressure);
    for (ts.runs.items, ts.ghosts.items) |run, ghost| {
        if (run.kind == .text) try std.testing.expect(ghost);
    }
    try std.testing.expect(buf.head - buf.tail > 0 and buf.head - buf.tail <= 48);
    buf.drain(ts.sink(), .frame);
    try std.testing.expectEqual(buf.head, buf.tail);
    try std.testing.expect(std.mem.endsWith(u8, ts.bytes.items, "next\r\n"));
}

test "pressure without an obsolete prefix makes progress" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 4096);
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    var input: [4096]u8 = undefined;
    @memset(&input, 'x');
    buf.append(&input);
    buf.drain(ts.sink(), .pressure);
    try std.testing.expectEqual(buf.head, buf.tail);
    try std.testing.expectEqualStrings(&input, ts.bytes.items);
    try std.testing.expect(!buf.retain_live);
}

test "a future open string stays behind retained live text" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 4096);
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    var input: [3600]u8 = undefined;
    for (0..600) |i| @memcpy(input[i * 6 ..][0..6], "line\r\n");
    buf.append(&input);
    buf.append("visible\x1b]0;unfinished");
    buf.drain(ts.sink(), .pressure);
    try std.testing.expect(buf.pending());
    try std.testing.expect(buf.open == null);
    buf.drain(ts.sink(), .frame);
    try std.testing.expect(buf.open != null);
    try std.testing.expectEqual(buf.head, buf.tail);
    buf.append("\x07after");
    buf.drain(ts.sink(), .frame);
    try std.testing.expect(buf.open == null);
    try std.testing.expect(std.mem.endsWith(u8, ts.bytes.items, "visible\x1b]0;unfinished\x07after"));
}

test "stream completion across the mirror survives partial pressure consumption" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 4096);
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    buf.head = 4090;
    buf.tail = 4090;
    buf.append("\x1b]0;");
    buf.drain(ts.sink(), .frame);
    try std.testing.expect(buf.open != null);
    buf.append("payload\x07");
    var input: [3600]u8 = undefined;
    for (0..600) |i| @memcpy(input[i * 6 ..][0..6], "line\r\n");
    buf.append(&input);
    buf.drain(ts.sink(), .pressure);
    try std.testing.expect(buf.open == null);
    try std.testing.expect(buf.tail <= buf.head);
    try std.testing.expect(buf.head - buf.tail > 0 and buf.head - buf.tail <= 48);
    try std.testing.expectEqual(@as(usize, 1), std.mem.count(u8, ts.bytes.items, "\x1b]0;payload\x07"));
    buf.drain(ts.sink(), .frame);
    try std.testing.expectEqual(buf.head, buf.tail);
}

test "unprovable pressure has quarter-ring hysteresis rather than one-read rescans" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 4096);
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    var input: [3200]u8 = undefined;
    for (0..800) |i| @memcpy(input[i * 4 ..][0..4], "\x1b[mX");
    buf.append(&input);
    buf.drain(ts.sink(), .pressure);
    try std.testing.expect(buf.tail >= buf.capacity / 4);
    try std.testing.expect(buf.pending());
    buf.append("Y");
    try std.testing.expect(!buf.underPressure());
    buf.drain(ts.sink(), .frame);
    try std.testing.expectEqualStrings(&input, ts.bytes.items[0..input.len]);
    try std.testing.expectEqual(@as(u8, 'Y'), ts.bytes.items[input.len]);
}

test "dense obsolete lines keep lookahead across metadata windows before the progress floor" {
    const gpa = std.testing.allocator;
    var buf = try CircBuffer.create(gpa, 64 * 1024);
    defer buf.destroy();
    var ts = TestSink{ .gpa = gpa, .view_ = .{ .rows = 4, .alt = false } };
    defer ts.deinit();
    var input: [60000]u8 = undefined;
    for (0..30000) |i| @memcpy(input[i * 2 ..][0..2], "X\n");
    buf.append(&input);
    buf.drain(ts.sink(), .pressure);
    for (ts.runs.items, ts.ghosts.items) |run, ghost| {
        if (run.kind == .text) try std.testing.expect(ghost);
    }
    try std.testing.expect(buf.head - buf.tail > 0 and buf.head - buf.tail <= 16);
    buf.drain(ts.sink(), .frame);
    try std.testing.expectEqual(buf.head, buf.tail);
}
