//! Kitty graphics protocol. Decode and place images on the CPU grid.

const std = @import("std");
const Sixel = @import("sixel.zig");
const CtlString = @import("ctlstring.zig");

const ImageCodec = @import("image.zig");
const Anchor = @import("grid.zig").Grid.Anchor;

/// Largest raw (f=24/32) image side and payload/pixel size of one image
/// (kitty's limits). Encoded images (PNG, JPEG, GIF) are limited by the
/// decoder, `ImageCodec.max_dimension`.
const max_dim: u32 = 10000;
pub const max_bytes: usize = 320 * 1024 * 1024;
const max_images: usize = 64;
pub const max_placements: usize = 64;

/// Kitty Unicode placeholder: a cell that shows one cell of a virtual
/// placement (`U=1`). Its foreground color names the image (low 24 bits,
/// `Style.image`); combining diacritics give the row, column and the id's
/// high byte, in that order.
pub const placeholder: u21 = 0x10EEEE;

/// The placeholder diacritics in value order (kitty's
/// rowcolumn-diacritics.txt): the n-th one stands for n.
const diacritics = [_]u21{
    0x0305, 0x030D, 0x030E, 0x0310, 0x0312, 0x033D, 0x033E, 0x033F, 0x0346, 0x034A, 0x034B, 0x034C,
    0x0350, 0x0351, 0x0352, 0x0357, 0x035B, 0x0363, 0x0364, 0x0365, 0x0366, 0x0367, 0x0368, 0x0369,
    0x036A, 0x036B, 0x036C, 0x036D, 0x036E, 0x036F, 0x0483, 0x0484, 0x0485, 0x0486, 0x0487, 0x0592,
    0x0593, 0x0594, 0x0595, 0x0597, 0x0598, 0x0599, 0x059C, 0x059D, 0x059E, 0x059F, 0x05A0, 0x05A1,
    0x05A8, 0x05A9, 0x05AB, 0x05AC, 0x05AF, 0x05C4, 0x0610, 0x0611, 0x0612, 0x0613, 0x0614, 0x0615,
    0x0616, 0x0617, 0x0657, 0x0658, 0x0659, 0x065A, 0x065B, 0x065D, 0x065E, 0x06D6, 0x06D7, 0x06D8,
    0x06D9, 0x06DA, 0x06DB, 0x06DC, 0x06DF, 0x06E0, 0x06E1, 0x06E2, 0x06E4, 0x06E7, 0x06E8, 0x06EB,
    0x06EC, 0x0730, 0x0732, 0x0733, 0x0735, 0x0736, 0x073A, 0x073D, 0x073F, 0x0740, 0x0741, 0x0743,
    0x0745, 0x0747, 0x0749, 0x074A, 0x07EB, 0x07EC, 0x07ED, 0x07EE, 0x07EF, 0x07F0, 0x07F1, 0x07F3,
    0x0816, 0x0817, 0x0818, 0x0819, 0x081B, 0x081C, 0x081D, 0x081E, 0x081F, 0x0820, 0x0821, 0x0822,
    0x0823, 0x0825, 0x0826, 0x0827, 0x0829, 0x082A, 0x082B, 0x082C, 0x082D, 0x0951, 0x0953, 0x0954,
    0x0F82, 0x0F83, 0x0F86, 0x0F87, 0x135D, 0x135E, 0x135F, 0x17DD, 0x193A, 0x1A17, 0x1A75, 0x1A76,
    0x1A77, 0x1A78, 0x1A79, 0x1A7A, 0x1A7B, 0x1A7C, 0x1B6B, 0x1B6D, 0x1B6E, 0x1B6F, 0x1B70, 0x1B71,
    0x1B72, 0x1B73, 0x1CD0, 0x1CD1, 0x1CD2, 0x1CDA, 0x1CDB, 0x1CE0, 0x1DC0, 0x1DC1, 0x1DC3, 0x1DC4,
    0x1DC5, 0x1DC6, 0x1DC7, 0x1DC8, 0x1DC9, 0x1DCB, 0x1DCC, 0x1DD1, 0x1DD2, 0x1DD3, 0x1DD4, 0x1DD5,
    0x1DD6, 0x1DD7, 0x1DD8, 0x1DD9, 0x1DDA, 0x1DDB, 0x1DDC, 0x1DDD, 0x1DDE, 0x1DDF, 0x1DE0, 0x1DE1,
    0x1DE2, 0x1DE3, 0x1DE4, 0x1DE5, 0x1DE6, 0x1DFE, 0x20D0, 0x20D1, 0x20D4, 0x20D5, 0x20D6, 0x20D7,
    0x20DB, 0x20DC, 0x20E1, 0x20E7, 0x20E9, 0x20F0, 0x2CEF, 0x2CF0, 0x2CF1, 0x2DE0, 0x2DE1, 0x2DE2,
    0x2DE3, 0x2DE4, 0x2DE5, 0x2DE6, 0x2DE7, 0x2DE8, 0x2DE9, 0x2DEA, 0x2DEB, 0x2DEC, 0x2DED, 0x2DEE,
    0x2DEF, 0x2DF0, 0x2DF1, 0x2DF2, 0x2DF3, 0x2DF4, 0x2DF5, 0x2DF6, 0x2DF7, 0x2DF8, 0x2DF9, 0x2DFA,
    0x2DFB, 0x2DFC, 0x2DFD, 0x2DFE, 0x2DFF, 0xA66F, 0xA67C, 0xA67D, 0xA6F0, 0xA6F1, 0xA8E0, 0xA8E1,
    0xA8E2, 0xA8E3, 0xA8E4, 0xA8E5, 0xA8E6, 0xA8E7, 0xA8E8, 0xA8E9, 0xA8EA, 0xA8EB, 0xA8EC, 0xA8ED,
    0xA8EE, 0xA8EF, 0xA8F0, 0xA8F1, 0xAAB0, 0xAAB2, 0xAAB3, 0xAAB7, 0xAAB8, 0xAABE, 0xAABF, 0xAAC1,
    0xFE20, 0xFE21, 0xFE22, 0xFE23, 0xFE24, 0xFE25, 0xFE26, 0x10A0F, 0x10A38, 0x1D185, 0x1D186,
    0x1D187, 0x1D188, 0x1D189, 0x1D1AA, 0x1D1AB, 0x1D1AC, 0x1D1AD, 0x1D242, 0x1D243, 0x1D244,
};

/// The number a placeholder diacritic stands for, or null.
pub fn diacriticValue(cp: u32) ?u32 {
    var lo: usize = 0;
    var hi: usize = diacritics.len;
    while (lo < hi) {
        const mid = (lo + hi) / 2;
        if (diacritics[mid] == cp) return @intCast(mid);
        if (diacritics[mid] < cp) lo = mid + 1 else hi = mid;
    }
    return null;
}

/// A buffer holding the APC string being fed that the owner can give away
/// (see `Store.FeedOptions.donor`): `take` returns the whole allocation,
/// made with the allocator passed, that holds the string at `off`; or null.
pub const Donor = struct {
    ctx: *anyopaque,
    off: usize,
    take: *const fn (ctx: *anyopaque, allocator: std.mem.Allocator) ?[]u8,
};

pub const Command = struct {
    action: u8 = 't',
    format: u32 = 32,
    transmission: u8 = 'd',
    compression: u8 = 0,
    /// Uncompressed encoded-image byte size (`S`, required with `f=100,o=z`).
    data_size: u32 = 0,
    id: u32 = 0,
    place_id: u32 = 0,
    more: bool = false,
    width: u32 = 0,
    height: u32 = 0,
    columns: u32 = 0,
    rows: u32 = 0,
    src_x: u32 = 0,
    src_y: u32 = 0,
    src_w: u32 = 0,
    src_h: u32 = 0,
    delete: u8 = 'a',
    quiet: u32 = 0,
    cursor_move: bool = true,
    /// `U=1`: a virtual placement, shown only through placeholder cells.
    virtual: bool = false,
    payload: []const u8 = &.{},
};

const Bitmap = ImageCodec.Bitmap;

pub const Image = struct {
    id: u32,
    width: u32,
    height: u32,
    /// Decoded pixels; empty until the image is first drawn (`decodeVisible`)
    /// or when decoding failed.
    rgba: []u8,
    /// The payload as transmitted, freed once decoded. Images that are
    /// deleted or scroll away before a frame shows them are never decoded.
    pending: ?Pending = null,
    /// Has been placed. Anonymous images expire with their last placement;
    /// named Kitty images stay cached for a=p until data deletion or quota
    /// pressure (bounded by both image count and cache bytes).
    placed: bool = false,
    /// The id was assigned here (sixel, or a transfer without `i=`).
    assigned: bool = false,
    /// Stable quota charge: max(encoded payload, decoded RGBA), unchanged by
    /// lazy decode so parse/paint scheduling cannot change cache eviction.
    cache_cost: usize = 0,
    /// Unique per stored pixel content (`Store.next_serial`): the renderer
    /// treats an unchanged serial as unchanged pixels, even if ids or buffer
    /// addresses are reused.
    serial: u64 = 0,
};

pub const Pending = struct {
    /// Base64 text (direct transmission), file bytes, or a sixel body.
    /// Compressed PNGs are inflated to file bytes to read their dimensions.
    data: []u8,
    /// The whole allocation `data` lies in when it was handed over with its
    /// stream buffer (empty: `data` is the allocation).
    owned: []u8 = &.{},
    b64: bool = false,
    format: u32 = 0,
    compression: u8 = 0,
    /// Inflated size (`S=`) of a still-compressed encoded image.
    data_size: u32 = 0,
    /// Set for a sixel body (decoded with a private default palette).
    sixel: ?Sixel.Params = null,

    pub fn free(self: Pending, allocator: std.mem.Allocator) void {
        allocator.free(if (self.owned.len != 0) self.owned else self.data);
    }
};

/// Decodes a pending payload (base64 → inflate → pixels, or sixel) and frees
/// it. Pure apart from the allocator, so it can run on a worker thread.
fn decodePending(allocator: std.mem.Allocator, pend: Pending, width: u32, height: u32) error{InvalidImage}!Bitmap {
    defer pend.free(allocator);
    if (pend.sixel) |params| return Sixel.decode(allocator, pend.data, params) catch error.InvalidImage;
    const raw = if (pend.b64)
        CtlString.decodeBase64(allocator, pend.data) orelse return error.InvalidImage
    else
        allocator.dupe(u8, pend.data) catch return error.InvalidImage;
    return decodeLoaded(allocator, raw, .{ .format = pend.format, .width = width, .height = height, .compression = pend.compression, .data_size = pend.data_size });
}

/// One background decode: the thread owns `pend` and fills `result`, then
/// sets `done`; the store joins it from `collectDecoded`.
const DecodeJob = struct {
    id: u32,
    /// `Image.serial` when started; a different serial at install time means
    /// the image was replaced or deleted and the result is discarded.
    serial: u64,
    pend: Pending,
    width: u32,
    height: u32,
    allocator: std.mem.Allocator,
    result: error{InvalidImage}!Bitmap = error.InvalidImage,
    done: std.atomic.Value(bool) = .init(false),
    thread: std.Thread = undefined,

    fn start(allocator: std.mem.Allocator, id: u32, serial: u64, pend: Pending, width: u32, height: u32) !*DecodeJob {
        const job = try allocator.create(DecodeJob);
        job.* = .{ .id = id, .serial = serial, .pend = pend, .width = width, .height = height, .allocator = allocator };
        job.thread = std.Thread.spawn(.{}, run, .{job}) catch |err| {
            allocator.destroy(job);
            return err;
        };
        return job;
    }

    fn run(job: *DecodeJob) void {
        job.result = decodePending(job.allocator, job.pend, job.width, job.height);
        job.done.store(true, .release);
    }
};

/// A sixel image (owned). With the shared palette (`params.palette` set)
/// it is decoded now, since decoding updates that palette in order; with a
/// private palette only its size is needed now and the pixels wait until it
/// is drawn.
pub fn sixelImage(allocator: std.mem.Allocator, body: []const u8, params: Sixel.Params) ?Image {
    if (params.palette == null) {
        const size = Sixel.measure(body, params);
        const data = allocator.dupe(u8, body) catch return null;
        return .{ .id = 0, .width = size.width, .height = size.height, .rgba = &.{}, .pending = .{ .data = data, .sixel = params } };
    }
    const b = Sixel.decode(allocator, body, params) catch return null;
    return .{ .id = 0, .width = b.width, .height = b.height, .rgba = b.rgba };
}

/// Cells (at least one) that `pixels` cover at `cell` pixels each.
fn cellsFor(pixels: u64, cell: u32) u32 {
    return @intCast(@min(std.math.maxInt(u32), @max(1, (pixels -| 1) / @max(cell, 1) + 1)));
}

pub const Placement = struct {
    image_id: u32,
    place_id: u32,
    col: i32,
    /// Absolute line (`Cursor.base` + screen row at placement time).
    row: i64,
    columns: u32,
    rows: u32,
    src_x: u32 = 0,
    src_y: u32 = 0,
    src_w: u32 = 0,
    src_h: u32 = 0,
    screen: u1,
    /// Actual cell coverage, including natural-size/aspect-scaled images.
    span_rows: u32 = 1,
    span_cols: u32 = 1,

    /// Where `cmd` puts its image with the cursor at `cursor`.
    fn of(cmd: Command, cursor: Cursor, which: u1) Placement {
        return .{
            .image_id = cmd.id,
            .place_id = cmd.place_id,
            .col = cursor.col,
            .row = cursor.base + cursor.row,
            .columns = cmd.columns,
            .rows = cmd.rows,
            .src_x = cmd.src_x,
            .src_y = cmd.src_y,
            .src_w = cmd.src_w,
            .src_h = cmd.src_h,
            .screen = which,
        };
    }

    /// The part of the image it shows (src_*), clamped to the image.
    pub fn crop(self: Placement, img: Image) struct { x: u32, y: u32, w: u32, h: u32 } {
        const x = @min(self.src_x, img.width);
        const y = @min(self.src_y, img.height);
        return .{
            .x = x,
            .y = y,
            .w = if (self.src_w == 0) img.width - x else @min(self.src_w, img.width - x),
            .h = if (self.src_h == 0) img.height - y else @min(self.src_h, img.height - y),
        };
    }

    pub fn pixelSize(self: Placement, img: Image, cell_w: u32, cell_h: u32) struct { width: u64, height: u64 } {
        const src = self.crop(img);
        const w = src.w;
        const h = src.h;
        if (w == 0 or h == 0) return .{ .width = 0, .height = 0 };
        var width: u64 = if (self.columns != 0) @as(u64, self.columns) * cell_w else w;
        var height: u64 = if (self.rows != 0) @as(u64, self.rows) * cell_h else h;
        if (self.columns != 0 and self.rows == 0 and w != 0)
            height = @intCast(@max(1, @min(std.math.maxInt(u64), @as(u128, width) * h / w)));
        if (self.rows != 0 and self.columns == 0 and h != 0)
            width = @intCast(@max(1, @min(std.math.maxInt(u64), @as(u128, height) * w / h)));
        return .{ .width = width, .height = height };
    }

    /// Cover as many cells as the image's pixels take at this cell size.
    fn setSpan(self: *Placement, img: Image, cell_w: u32, cell_h: u32) void {
        const size = self.pixelSize(img, @max(cell_w, 1), @max(cell_h, 1));
        self.span_rows = cellsFor(size.height, cell_h);
        self.span_cols = cellsFor(size.width, cell_w);
    }

    /// One past the last absolute line the placement covers.
    pub fn end(self: Placement) i64 {
        return self.row + @max(self.rows, self.span_rows);
    }

    /// Whether it shows on the `rows` lines from absolute line `base`.
    pub fn visible(self: Placement, base: i64, rows: u16) bool {
        return self.row < base + rows and self.end() > base;
    }
};

/// A `U=1` placement: the image fitted into `columns` x `rows` cells,
/// centered, drawn wherever placeholder cells name it. Not on the grid.
pub const Virtual = struct {
    image_id: u32,
    place_id: u32,
    columns: u32,
    rows: u32,

    /// The placement's size in cells (natural size where unset), by the
    /// rule a placement on the grid follows.
    pub fn cells(self: Virtual, img: Image, cell_w: u32, cell_h: u32) struct { cols: u32, rows: u32 } {
        const cw = @max(cell_w, 1);
        const ch = @max(cell_h, 1);
        const p: Placement = .{ .image_id = self.image_id, .place_id = self.place_id, .col = 0, .row = 0, .columns = self.columns, .rows = self.rows, .screen = 0 };
        const size = p.pixelSize(img, cw, ch);
        return .{ .cols = cellsFor(size.width, cw), .rows = cellsFor(size.height, ch) };
    }
};

pub const Cursor = struct {
    row: u16 = 0,
    col: u16 = 0,
    /// Absolute line of screen row 0 (`Grid.base`).
    base: i64 = 0,
};

/// A placement's size in cells.
pub const Span = struct { cols: u32, rows: u32 };

pub fn isPrefix(s: []const u8) bool {
    return s.len >= 3 and s[0] == 0x1b and s[1] == '_' and s[2] == 'G';
}

/// `bytes` is an APC kitty body (`Gkey=value;payload`) or a full `ESC _ G ... ST`.
pub fn parse(bytes: []const u8) ?Command {
    var s = bytes;
    if (s.len >= 3 and s[0] == 0x1b and s[1] == '_' and s[2] == 'G') {
        s = s[3..];
        if (s.len >= 2 and s[s.len - 2] == 0x1b and s[s.len - 1] == '\\') {
            s = s[0 .. s.len - 2];
        }
    } else if (s.len >= 1 and s[0] == 'G') {
        s = s[1..];
    }
    const semi = std.mem.indexOfScalar(u8, s, ';');
    const keys = if (semi) |n| s[0..n] else s;
    const payload = if (semi) |n| s[n + 1 ..] else &.{};
    var cmd: Command = .{ .payload = payload };
    var it = std.mem.splitScalar(u8, keys, ',');
    while (it.next()) |pair| {
        if (pair.len < 3 or pair[1] != '=') continue;
        const v = pair[2..];
        switch (pair[0]) {
            'a' => if (v.len == 1) {
                cmd.action = v[0];
            },
            'f' => cmd.format = std.fmt.parseUnsigned(u32, v, 10) catch cmd.format,
            't' => if (v.len == 1) {
                cmd.transmission = v[0];
            },
            'o' => if (v.len == 1) {
                cmd.compression = v[0];
            },
            'S' => cmd.data_size = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'i' => cmd.id = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'p' => cmd.place_id = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'm' => cmd.more = v.len == 1 and v[0] == '1',
            's' => cmd.width = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'v' => cmd.height = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'c' => cmd.columns = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'r' => cmd.rows = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'x' => cmd.src_x = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'y' => cmd.src_y = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'w' => cmd.src_w = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'h' => cmd.src_h = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'C' => cmd.cursor_move = !(v.len == 1 and v[0] == '1'),
            'U' => cmd.virtual = v.len == 1 and v[0] == '1',
            'q' => cmd.quiet = std.fmt.parseUnsigned(u32, v, 10) catch 0,
            'd' => if (v.len == 1) {
                cmd.delete = v[0];
            },
            else => {},
        }
    }
    return cmd;
}

pub const Store = struct {
    allocator: std.mem.Allocator,
    images: std.ArrayList(Image) = .empty,
    placements: std.ArrayList(Placement) = .empty,
    /// `U=1` placements (at most `max_placements`).
    virtuals: std.ArrayList(Virtual) = .empty,
    chunks: std.ArrayList(u8) = .empty,
    assembling: bool = false,
    discarding: bool = false,
    pending: Command = .{},
    next_id: u32 = 1,
    /// Largest transfer (base64 or path) accepted.
    max_transfer: usize = max_bytes,
    /// Logical image-cache budget, excluding decode scratch/allocation slack.
    /// Each image reserves its larger encoded or decoded representation.
    max_cache_bytes: usize = max_bytes,
    reply: [128]u8 = undefined,
    reply_len: usize = 0,
    dirty: bool = false,
    next_serial: u64 = 1,
    /// Lower bound of `Placement.end()` per screen: history scrolls only
    /// scan placements once the oldest kept line reaches it.
    min_end: [2]i64 = @splat(std.math.maxInt(i64)),
    cell_w: u32 = 1,
    cell_h: u32 = 1,
    /// Decode visible images on worker threads (the app) instead of inside
    /// `decodeVisible` (tests, benchmarks). Undecoded images draw nothing.
    async_decode: bool = false,
    jobs: std.ArrayList(*DecodeJob) = .empty,

    const max_jobs = 4;

    pub fn init(allocator: std.mem.Allocator) Store {
        return .{ .allocator = allocator };
    }

    pub fn deinit(self: *Store) void {
        for (self.jobs.items) |job| {
            job.thread.join();
            if (job.result) |bmp| self.allocator.free(bmp.rgba) else |_| {}
            self.allocator.destroy(job);
        }
        self.jobs.deinit(self.allocator);
        self.clear();
        self.chunks.deinit(self.allocator);
        self.placements.deinit(self.allocator);
        self.virtuals.deinit(self.allocator);
        self.images.deinit(self.allocator);
        self.* = undefined;
    }

    pub fn clear(self: *Store) void {
        for (self.images.items) |img| self.release(img);
        self.images.clearRetainingCapacity();
        self.placements.clearRetainingCapacity();
        self.virtuals.clearRetainingCapacity();
        self.min_end = @splat(std.math.maxInt(i64));
        self.chunks.clearRetainingCapacity();
        self.assembling = false;
        self.discarding = false;
        self.pending = .{};
        self.chunks.clearAndFree(self.allocator);
    }

    pub fn dropScreen(self: *Store, which: u1) void {
        var i: usize = self.placements.items.len;
        while (i > 0) {
            i -= 1;
            if (self.placements.items[i].screen == which) {
                _ = self.placements.orderedRemove(i);
            }
        }
        self.gcUnplaced();
    }

    /// Anonymous images have no reusable client id; free their orphan data.
    fn gcUnplaced(self: *Store) void {
        var i: usize = self.images.items.len;
        while (i > 0) {
            i -= 1;
            const img = self.images.items[i];
            if (!img.assigned or !img.placed or self.hasPlacement(img.id)) continue;
            self.release(img);
            _ = self.images.orderedRemove(i);
        }
    }

    /// Free anonymous image data when its last placement expires.
    fn freeIfOrphan(self: *Store, id: u32) void {
        const img = self.find(id) orelse return;
        if (img.assigned and img.placed and !self.hasPlacement(id)) self.removeImage(id);
    }

    fn hasPlacement(self: *const Store, id: u32) bool {
        for (self.placements.items) |p| {
            if (p.image_id == id) return true;
        }
        for (self.virtuals.items) |v| {
            if (v.image_id == id) return true;
        }
        return false;
    }

    /// The virtual placement placeholder cells naming `id` (and, when not
    /// 0, `place_id`) show.
    pub fn virtualFor(self: *const Store, id: u32, place_id: u32) ?Virtual {
        for (self.virtuals.items) |v| {
            if (v.image_id == id and (place_id == 0 or v.place_id == place_id)) return v;
        }
        return null;
    }

    /// False when the placement could not be stored (out of memory).
    fn placeVirtual(self: *Store, cmd: Command) bool {
        const v = Virtual{ .image_id = cmd.id, .place_id = cmd.place_id, .columns = cmd.columns, .rows = cmd.rows };
        for (self.virtuals.items) |*old| {
            if (old.image_id == cmd.id and old.place_id == cmd.place_id) {
                old.* = v;
                self.dirty = true;
                return true;
            }
        }
        if (self.virtuals.items.len >= max_placements) _ = self.virtuals.orderedRemove(0);
        self.virtuals.append(self.allocator, v) catch return false;
        if (self.findMut(cmd.id)) |img| img.placed = true;
        self.gcUnplaced();
        self.dirty = true;
        return true;
    }

    /// History scrolled: drops placements whose last line is older than
    /// `oldest`. O(1) until the oldest kept line reaches `min_end`.
    pub fn expire(self: *Store, which: u1, oldest: i64) void {
        if (oldest < self.min_end[which]) return;
        var low: i64 = std.math.maxInt(i64);
        var i: usize = self.placements.items.len;
        while (i > 0) {
            i -= 1;
            const p = self.placements.items[i];
            if (p.screen != which) continue;
            if (p.end() <= oldest) {
                _ = self.placements.orderedRemove(i);
                self.freeIfOrphan(p.image_id);
            } else {
                low = @min(low, p.end());
            }
        }
        self.min_end[which] = low;
    }

    /// Rows `top..bottom` (screen rows from `base`) scrolled up by `n`
    /// without entering history: placements starting there move with them,
    /// and are dropped once they leave the top of the region. A placement
    /// partly above the region keeps moving until it is fully out.
    pub fn scrollRegion(self: *Store, which: u1, base: i64, top: u16, bottom: u16, n: u16) void {
        const lo = base + top;
        const hi = base + bottom;
        var i: usize = self.placements.items.len;
        while (i > 0) {
            i -= 1;
            const p = &self.placements.items[i];
            if (p.screen != which or p.end() <= lo or p.row > hi) continue;
            p.row -= n;
            if (p.end() <= lo) {
                const id = p.image_id;
                _ = self.placements.orderedRemove(i);
                self.freeIfOrphan(id);
            } else {
                self.min_end[which] = @min(self.min_end[which], p.end());
            }
        }
    }

    /// Reflow changes anchor line numbers; font/DPI changes can change the
    /// cell coverage of natural-size placements. Neither discards pixels.
    pub fn placementsChanged(self: *Store) void {
        self.min_end = @splat(std.math.maxInt(i64));
        for (self.placements.items) |*p| {
            const img = self.find(p.image_id) orelse continue;
            p.setSpan(img.*, self.cell_w, self.cell_h);
            self.min_end[p.screen] = @min(self.min_end[p.screen], p.end());
        }
        self.dirty = true;
    }

    /// Where screen `which`'s placements sit, for a reflow to move; at most
    /// `max_placements`. `moveTo` takes them back in the same order.
    pub fn anchors(self: *const Store, which: u1, out: *[max_placements]Anchor) []Anchor {
        var n: usize = 0;
        for (self.placements.items) |p| {
            if (p.screen != which) continue;
            out[n] = .{ .row = p.row, .col = p.col };
            n += 1;
        }
        return out[0..n];
    }

    pub fn moveTo(self: *Store, which: u1, moved: []const Anchor) void {
        var i: usize = 0;
        for (self.placements.items) |*p| {
            if (p.screen != which) continue;
            p.row = moved[i].row;
            p.col = moved[i].col;
            i += 1;
        }
        self.placementsChanged();
    }

    pub fn hasPlacements(self: *const Store) bool {
        return self.placements.items.len != 0;
    }

    pub fn setCellSize(self: *Store, cell_w: u32, cell_h: u32) void {
        if (self.cell_w == @max(cell_w, 1) and self.cell_h == @max(cell_h, 1)) return;
        self.cell_w = @max(cell_w, 1);
        self.cell_h = @max(cell_h, 1);
        self.placementsChanged();
    }

    /// The cells `width` x `height` pixels cover at the current cell size.
    pub fn spanOf(self: *const Store, width: u64, height: u64) Span {
        return .{ .cols = cellsFor(width, self.cell_w), .rows = cellsFor(height, self.cell_h) };
    }

    pub fn find(self: *const Store, id: u32) ?*const Image {
        for (self.images.items) |*img| {
            if (img.id == id) return img;
        }
        return null;
    }

    pub const FeedOptions = struct {
        /// `bytes` are the run `donor.off..+len` of a buffer the donor can
        /// hand over: a complete direct transmission then keeps that buffer
        /// (its base64 stays where read(2) wrote it) instead of copying the
        /// payload into `chunks`. `bytes` must not be used after.
        donor: ?Donor = null,
    };

    pub const Fed = struct {
        /// Where the command moved the cursor.
        cursor: ?Cursor = null,
        /// The reply owed (APC `i=…[,p=…];OK`); valid until the next feed.
        reply: []const u8 = "",
        /// Images or placements changed, so the screen needs drawing.
        changed: bool = false,
    };

    /// Apply one APC G command.
    pub fn feed(self: *Store, bytes: []const u8, cursor: Cursor, cols: u16, rows: u16, which: u1, options: FeedOptions) Fed {
        self.reply_len = 0;
        self.dirty = false;
        const moved = self.apply(bytes, cursor, cols, rows, which, options.donor);
        return .{ .cursor = moved, .reply = self.reply[0..self.reply_len], .changed = self.dirty };
    }

    fn apply(self: *Store, bytes: []const u8, cursor: Cursor, cols: u16, rows: u16, which: u1, donor: ?Donor) ?Cursor {
        const cmd = parse(bytes) orelse return null;
        if (cmd.action == 'q') {
            self.query(cmd);
            return null;
        }
        if (cmd.action == 'd') {
            // `delete` marks the store dirty only if it removed something.
            self.delete(cmd, cursor, which, cols, rows);
            return null;
        }
        if (cmd.action == 'p') {
            if (self.find(cmd.id) == null) {
                self.fail(cmd, "ENOENT:image not found");
                return null;
            }
            if (cmd.virtual) {
                if (self.placeVirtual(cmd)) self.ok(cmd) else self.fail(cmd, "ENOMEM:out of memory");
                return null;
            }
            if (!self.place(cmd, cursor, which)) {
                self.fail(cmd, "ENOMEM:out of memory");
                return null;
            }
            self.ok(cmd);
            self.dirty = true;
            return self.movedCursor(cmd, cursor, cols, rows);
        }
        // Animation / compose: icat GIFs send a=f / a=a after the first frame.
        // Do not reply — leftover APC is echoed by the shell as EINVAL:...
        if (cmd.action == 'f' or cmd.action == 'a' or cmd.action == 'c') return null;
        if (cmd.action != 't' and cmd.action != 'T' and cmd.action != 0) return null;
        if (cmd.transmission != 'd' and cmd.transmission != 'f' and cmd.transmission != 't') return null;

        // Once a multipart transfer exceeds the limit, ignore its remaining
        // chunks through m=0 so that a tail cannot become a new image.
        if (self.discarding) {
            if (!cmd.more) self.discarding = false;
            return null;
        }
        if (!self.assembling) {
            self.pending = cmd;
            self.chunks.clearRetainingCapacity();
        }
        if (cmd.payload.len > self.max_transfer -| self.chunks.items.len) {
            self.fail(self.pending, "EINVAL:transfer too large");
            self.assembling = false;
            self.discarding = cmd.more;
            self.chunks.clearAndFree(self.allocator);
            self.pending = .{};
            return null;
        }
        if (donor) |d| if (!self.assembling and !cmd.more and cmd.transmission == 'd' and cmd.payload.len != 0) {
            const at = @intFromPtr(cmd.payload.ptr) -% @intFromPtr(bytes.ptr);
            if (at <= bytes.len and cmd.payload.len <= bytes.len - at) {
                if (d.take(d.ctx, self.allocator)) |buf| {
                    var done = cmd;
                    done.payload = buf[d.off + at ..][0..cmd.payload.len];
                    return self.finish(done, buf, cursor, cols, rows, which);
                }
            }
        };
        self.chunks.appendSlice(self.allocator, cmd.payload) catch {
            self.assembling = false;
            self.discarding = cmd.more;
            self.chunks.clearRetainingCapacity();
            self.pending = .{};
            return null;
        };
        if (cmd.more) {
            self.assembling = true;
            return null;
        }
        self.assembling = false;
        var done = self.pending;
        done.more = false;
        done.payload = self.chunks.items;
        if (cmd.id != 0) done.id = cmd.id;
        if (cmd.action != 0 and cmd.action != 't') done.action = cmd.action;
        return self.finish(done, null, cursor, cols, rows, which);
    }

    fn query(self: *Store, cmd: Command) void {
        if (cmd.compression != 0 and cmd.compression != 'z') {
            self.fail(cmd, "EINVAL:unsupported compression");
            return;
        }
        switch (cmd.transmission) {
            'd' => self.ok(cmd),
            'f', 't' => {
                if (payloadPathExists(self.allocator, cmd.payload)) self.ok(cmd) else self.fail(cmd, "ENOENT");
            },
            else => self.fail(cmd, "EINVAL:unsupported transmission"),
        }
    }

    fn ok(self: *Store, cmd: Command) void {
        self.replyStatus(cmd, "OK", false);
    }

    fn fail(self: *Store, cmd: Command, msg: []const u8) void {
        self.replyStatus(cmd, msg, true);
    }

    fn replyStatus(self: *Store, cmd: Command, msg: []const u8, is_error: bool) void {
        if (cmd.quiet >= 2) return;
        if (cmd.quiet == 1 and !is_error) return;
        // Clients use both ids to match placement acknowledgements.
        const out = if (cmd.id != 0 and cmd.place_id != 0)
            std.fmt.bufPrint(&self.reply, "\x1b_Gi={d},p={d};{s}\x1b\\", .{ cmd.id, cmd.place_id, msg })
        else if (cmd.id != 0)
            std.fmt.bufPrint(&self.reply, "\x1b_Gi={d};{s}\x1b\\", .{ cmd.id, msg })
        else
            std.fmt.bufPrint(&self.reply, "\x1b_G;{s}\x1b\\", .{msg});
        self.reply_len = (out catch {
            self.reply_len = 0;
            return;
        }).len;
    }

    /// `owned`: the allocation `cmd.payload` lies in (a taken stream buffer);
    /// the image keeps it, or it is freed on failure.
    fn finish(self: *Store, cmd: Command, owned: ?[]u8, cursor: Cursor, cols: u16, rows: u16, which: u1) ?Cursor {
        const img = self.load(cmd, owned) catch {
            self.chunks.clearAndFree(self.allocator);
            self.fail(cmd, "EINVAL:could not load image");
            return null;
        };
        const id = if (cmd.id != 0) cmd.id else self.takeId();
        var stored = img;
        stored.id = id;
        stored.assigned = cmd.id == 0;
        self.upsertImage(stored) catch {
            self.release(stored);
            self.fail(cmd, "EINVAL:could not load image");
            return null;
        };
        var placed = cmd;
        placed.id = id;
        self.dirty = true;
        const shown = if (cmd.action != 'T') true else if (cmd.virtual) self.placeVirtual(placed) else self.place(placed, cursor, which);
        if (!shown) {
            self.fail(placed, "ENOMEM:out of memory");
            return null;
        }
        self.ok(placed);
        if (cmd.action == 'T' and !cmd.virtual) return self.movedCursor(placed, cursor, cols, rows);
        return null;
    }

    fn release(self: *Store, img: Image) void {
        self.allocator.free(img.rgba);
        if (img.pending) |p| p.free(self.allocator);
    }

    /// Image dimensions and its payload, without decoding pixels: raw formats
    /// take `s`/`v`, encoded formats their header (base64-decoding and
    /// inflating only as much as it needs), so pixels are decoded off the
    /// main thread when first visible. A direct transfer's base64 moves out
    /// of `chunks` instead of being copied.
    fn load(self: *Store, cmd: Command, owned: ?[]u8) error{InvalidImage}!Image {
        const allocator = self.allocator;
        if (cmd.payload.len == 0 or (cmd.compression != 0 and cmd.compression != 'z')) {
            if (owned) |o| allocator.free(o);
            return error.InvalidImage;
        }
        const b64 = cmd.transmission == 'd';
        const data: []u8 = if (owned) |o|
            o[@intFromPtr(cmd.payload.ptr) - @intFromPtr(o.ptr) ..][0..cmd.payload.len]
        else if (b64)
            self.chunks.toOwnedSlice(allocator) catch return error.InvalidImage
        else
            loadPayload(allocator, cmd) catch return error.InvalidImage;
        var pend: Pending = .{ .data = data, .owned = owned orelse &.{}, .b64 = b64, .format = cmd.format, .compression = cmd.compression };
        errdefer pend.free(allocator);
        const encoded_size = data.len;
        if (!b64) self.chunks.clearAndFree(allocator);
        var w = cmd.width;
        var h = cmd.height;
        var sized = false;
        if (cmd.compression != 0) {
            _ = try compressionSize(cmd);
            if (cmd.format != 24 and cmd.format != 32) {
                // Encoded images need their header for placement geometry:
                // a compressed PNG inflates only up to its IHDR now.
                if (inflatedPngSize(allocator, pend.data, pend.b64, &w, &h)) {
                    sized = true;
                    pend.data_size = cmd.data_size;
                } else {
                    // Another format inside zlib: inflate it whole.
                    const compressed = if (b64) CtlString.decodeBase64(allocator, data) orelse return error.InvalidImage else allocator.dupe(u8, data) catch return error.InvalidImage;
                    const raw = try inflatePayload(allocator, compressed, cmd);
                    pend.free(allocator);
                    pend = .{ .data = raw, .format = cmd.format };
                }
            }
        }
        switch (cmd.format) {
            24, 32 => if (pend.compression == 0 and !pngSize(pend.data, pend.b64, &w, &h) and (w == 0 or h == 0 or w > max_dim or h > max_dim)) return error.InvalidImage,
            else => if (!sized and !pngSize(pend.data, pend.b64, &w, &h) and !encodedSize(allocator, pend.data, pend.b64, &w, &h)) return error.InvalidImage,
        }
        return .{ .id = 0, .width = w, .height = h, .rgba = &.{}, .pending = pend, .cache_cost = @max(encoded_size, pend.data.len) };
    }

    /// Decode the images of placements visible on `which`'s view: rows
    /// `0..rows` counted from absolute line `base`.
    pub fn decodeVisible(self: *Store, which: u1, base: i64, rows: u16) void {
        var ids: [2 * max_placements]u32 = undefined;
        var n: usize = 0;
        // Placeholder cells may show a virtual placement anywhere.
        for (self.virtuals.items) |v| {
            const img = self.find(v.image_id) orelse continue;
            if (img.pending == null) continue;
            if (std.mem.indexOfScalar(u32, ids[0..n], v.image_id) != null) continue;
            ids[n] = v.image_id;
            n += 1;
        }
        for (self.placements.items) |p| {
            if (p.screen != which) continue;
            const img = self.find(p.image_id) orelse continue;
            if (img.pending == null or !p.visible(base, rows)) continue;
            if (std.mem.indexOfScalar(u32, ids[0..n], p.image_id) != null) continue;
            ids[n] = p.image_id;
            n += 1;
        }
        var installed = false;
        for (ids[0..n]) |id| {
            const img = self.findMut(id) orelse continue;
            const pend = img.pending orelse continue;
            if (self.async_decode and self.jobs.items.len < max_jobs) {
                if (DecodeJob.start(self.allocator, id, img.serial, pend, img.width, img.height)) |job| {
                    self.jobs.append(self.allocator, job) catch {
                        // Keep the store consistent: finish this one inline.
                        job.thread.join();
                        img.pending = null;
                        installed = self.install(id, img.serial, job.result) or installed;
                        self.allocator.destroy(job);
                        continue;
                    };
                    // Draws nothing until `collectDecoded` installs it.
                    img.pending = null;
                    continue;
                } else |_| {}
            } else if (self.async_decode) continue; // Busy: retry next frame.
            img.pending = null;
            installed = self.install(id, img.serial, decodePending(self.allocator, pend, img.width, img.height)) or installed;
        }
        if (installed) self.placementsChanged();
    }

    /// Installs finished background decodes. True when any job finished:
    /// an image changed, or a slot freed up for an image `decodeVisible`
    /// had to leave pending, so the caller must prepare and draw again.
    pub fn collectDecoded(self: *Store) bool {
        var installed = false;
        var collected = false;
        var i: usize = 0;
        while (i < self.jobs.items.len) {
            const job = self.jobs.items[i];
            if (!job.done.load(.acquire)) {
                i += 1;
                continue;
            }
            job.thread.join();
            _ = self.jobs.swapRemove(i);
            collected = true;
            installed = self.install(job.id, job.serial, job.result) or installed;
            self.allocator.destroy(job);
        }
        if (installed) self.placementsChanged();
        return collected;
    }

    /// Waits for every background decode, then installs them.
    pub fn finishDecodes(self: *Store) bool {
        for (self.jobs.items) |job| {
            while (!job.done.load(.acquire)) std.Thread.yield() catch {};
        }
        return self.collectDecoded();
    }

    /// Stores decoded pixels for image `id` if it still holds the content
    /// (`serial`) the decode started from; otherwise discards them. A failed
    /// decode removes the image. True when the store changed.
    fn install(self: *Store, id: u32, serial: u64, result: error{InvalidImage}!Bitmap) bool {
        const img = self.find(id);
        const current = img != null and img.?.serial == serial;
        const bmp = result catch {
            if (!current) return false;
            self.removeImage(id);
            return true;
        };
        if (!current) {
            self.allocator.free(bmp.rgba);
            return false;
        }
        const cost = @max(img.?.cache_cost, bmp.rgba.len);
        if (!self.makeRoom(cost, id, false)) {
            self.allocator.free(bmp.rgba);
            self.removeImage(id);
            return true;
        }
        const now = self.findMut(id) orelse {
            self.allocator.free(bmp.rgba);
            return true;
        };
        now.rgba = bmp.rgba;
        now.cache_cost = cost;
        now.width = bmp.width;
        now.height = bmp.height;
        now.serial = self.newSerial();
        self.dirty = true;
        return true;
    }

    fn findMut(self: *Store, id: u32) ?*Image {
        for (self.images.items) |*img| {
            if (img.id == id) return img;
        }
        return null;
    }

    fn imageBytes(img: Image) usize {
        const rgba: usize = @intCast(@min(std.math.maxInt(usize), @as(u128, img.width) * img.height * 4));
        const encoded = if (img.pending) |p| p.data.len else img.rgba.len;
        return @max(img.cache_cost, @max(rgba, encoded));
    }

    pub fn cacheBytes(self: *const Store) usize {
        var total: usize = 0;
        for (self.images.items) |img| total +|= imageBytes(img);
        return total;
    }

    /// Prefer cached/unplaced images over anything still referenced by a
    /// visible or history placement. The protected id is being replaced.
    fn makeRoom(self: *Store, bytes: usize, protected: u32, inserting: bool) bool {
        if (bytes > self.max_cache_bytes) return false;
        while (true) {
            const old = if (self.find(protected)) |img| imageBytes(img.*) else 0;
            if (self.cacheBytes() - old <= self.max_cache_bytes - bytes and
                (!inserting or self.images.items.len < max_images)) return true;
            var victim: ?u32 = null;
            for (self.images.items) |img| {
                if (img.id == protected) continue;
                if (victim == null) victim = img.id;
                if (!self.hasPlacement(img.id)) {
                    victim = img.id;
                    break;
                }
            }
            self.removeImage(victim orelse return false);
        }
    }

    fn newSerial(self: *Store) u64 {
        const s = self.next_serial;
        self.next_serial += 1;
        return s;
    }

    fn upsertImage(self: *Store, img: Image) std.mem.Allocator.Error!void {
        var cached = img;
        cached.cache_cost = imageBytes(img);
        cached.serial = self.newSerial();
        const inserting = self.find(img.id) == null;
        if (inserting and self.images.items.len < max_images) try self.images.ensureUnusedCapacity(self.allocator, 1);
        if (!self.makeRoom(imageBytes(img), img.id, inserting)) return error.OutOfMemory;
        for (self.images.items) |*old| {
            if (old.id == img.id) {
                const id = old.id;
                self.release(old.*);
                old.* = cached;
                self.dropImagePlacements(id);
                return;
            }
        }
        self.images.appendAssumeCapacity(cached);
    }

    /// False when the placement could not be stored (out of memory).
    fn place(self: *Store, cmd: Command, cursor: Cursor, which: u1) bool {
        const img = self.findMut(cmd.id) orelse return false;
        var p = Placement.of(cmd, cursor, which);
        p.setSpan(img.*, self.cell_w, self.cell_h);
        if (cmd.place_id != 0) {
            for (self.placements.items) |*old| {
                if (old.image_id == cmd.id and old.place_id == cmd.place_id) {
                    old.* = p;
                    img.placed = true;
                    self.min_end[which] = @min(self.min_end[which], p.end());
                    return true;
                }
            }
        }
        if (self.placements.items.len >= max_placements) {
            _ = self.placements.orderedRemove(0);
            self.gcUnplaced();
        }
        self.placements.append(self.allocator, p) catch return false;
        // Eviction can compact the image array, so reacquire instead of
        // retaining img across gcUnplaced. New anonymous data is protected
        // as never-placed until its first placement actually exists.
        if (self.findMut(cmd.id)) |placed| placed.placed = true;
        self.min_end[which] = @min(self.min_end[which], p.end());
        return true;
    }

    fn delete(self: *Store, cmd: Command, cursor: Cursor, which: u1, cols: u16, rows: u16) void {
        // Any graphics deletion cancels a pending multipart upload.
        self.assembling = false;
        self.discarding = false;
        self.pending = .{};
        self.chunks.clearAndFree(self.allocator);
        const placements_before = self.placements.items.len;
        const virtuals_before = self.virtuals.items.len;
        const images_before = self.images.items.len;
        var affected: [max_placements]u32 = undefined;
        var n: usize = 0;
        for (self.placements.items) |p| {
            if (std.mem.indexOfScalar(u32, affected[0..n], p.image_id) != null) continue;
            affected[n] = p.image_id;
            n += 1;
        }
        const free_data = cmd.delete >= 'A' and cmd.delete <= 'Z';
        const kind: u8 = if (free_data) cmd.delete + ('a' - 'A') else cmd.delete;
        switch (kind) {
            'a' => self.dropVisible(which, cursor.base, rows),
            'i' => self.removePlacement(cmd.id, cmd.place_id),
            'p' => {
                if (cmd.src_x == 0 or cmd.src_y == 0 or cmd.src_x > cols or cmd.src_y > rows) return;
                var point = cursor;
                point.col = @intCast(cmd.src_x - 1);
                point.row = @intCast(cmd.src_y - 1);
                self.removeAtCursor(point, which);
            },
            'c' => self.removeAtCursor(cursor, which),
            else => return,
        }
        if (free_data) {
            for (affected[0..n]) |id| if (!self.hasPlacement(id)) self.removeImage(id);
            if (kind == 'i' and !self.hasPlacement(cmd.id)) self.removeImage(cmd.id);
        }
        self.gcUnplaced();
        if (self.placements.items.len == placements_before and self.virtuals.items.len == virtuals_before and
            self.images.items.len == images_before) return;
        self.placementsChanged();
    }

    /// The screen was cleared: drop placements that cover any of its rows
    /// (absolute lines `base..base + rows`).
    pub fn dropVisible(self: *Store, which: u1, base: i64, rows: u16) void {
        var i: usize = self.placements.items.len;
        var any = false;
        while (i > 0) {
            i -= 1;
            const p = self.placements.items[i];
            if (p.screen != which or !p.visible(base, rows)) continue;
            _ = self.placements.orderedRemove(i);
            any = true;
        }
        if (any) {
            self.gcUnplaced();
            self.dirty = true;
        }
    }

    fn removeImage(self: *Store, id: u32) void {
        var i: usize = self.images.items.len;
        while (i > 0) {
            i -= 1;
            if (self.images.items[i].id == id) {
                self.release(self.images.items[i]);
                _ = self.images.orderedRemove(i);
            }
        }
        self.dropImagePlacements(id);
    }

    fn dropImagePlacements(self: *Store, id: u32) void {
        var i: usize = self.placements.items.len;
        while (i > 0) {
            i -= 1;
            if (self.placements.items[i].image_id == id) {
                _ = self.placements.orderedRemove(i);
            }
        }
        self.removeVirtual(id, 0);
    }

    fn removeVirtual(self: *Store, id: u32, place_id: u32) void {
        var i: usize = self.virtuals.items.len;
        while (i > 0) {
            i -= 1;
            const v = self.virtuals.items[i];
            if (v.image_id == id and (place_id == 0 or v.place_id == place_id)) {
                _ = self.virtuals.orderedRemove(i);
            }
        }
    }

    fn removePlacement(self: *Store, id: u32, place_id: u32) void {
        var i: usize = self.placements.items.len;
        while (i > 0) {
            i -= 1;
            const p = self.placements.items[i];
            if (p.image_id == id and (place_id == 0 or p.place_id == place_id)) {
                _ = self.placements.orderedRemove(i);
            }
        }
        self.removeVirtual(id, place_id);
    }

    fn removeAtCursor(self: *Store, cursor: Cursor, which: u1) void {
        var i: usize = self.placements.items.len;
        while (i > 0) {
            i -= 1;
            const p = self.placements.items[i];
            const row = cursor.base + cursor.row;
            if (p.screen == which and p.row <= row and row < p.end() and
                p.col <= cursor.col and @as(i64, cursor.col) < @as(i64, p.col) + @max(p.columns, p.span_cols))
            {
                _ = self.placements.orderedRemove(i);
            }
        }
    }

    fn takeId(self: *Store) u32 {
        // Named and anonymous images share the protocol's nonzero id space.
        // At most max_images ids are occupied, so a free one is always nearby.
        while (true) {
            const id = self.next_id;
            self.next_id +%= 1;
            if (self.next_id == 0) self.next_id = 1;
            if (id != 0 and self.find(id) == null) return id;
        }
    }

    /// Store `img` (owned) under a fresh id and place it at `cursor`, at its
    /// natural size.
    /// False when it could not be stored (out of memory).
    pub fn placeImage(self: *Store, img: Image, cursor: Cursor, which: u1) bool {
        const id = self.takeId();
        var stored = img;
        stored.id = id;
        stored.assigned = true;
        self.upsertImage(stored) catch {
            self.release(stored);
            return false;
        };
        self.dirty = true;
        return self.place(.{ .id = id, .cursor_move = false }, cursor, which);
    }

    fn movedCursor(self: *const Store, cmd: Command, cursor: Cursor, cols: u16, rows: u16) ?Cursor {
        if (!cmd.cursor_move or cols == 0 or rows == 0) return null;
        const img = self.find(cmd.id) orelse return null;
        const size = Placement.of(cmd, cursor, 0).pixelSize(img.*, self.cell_w, self.cell_h);
        if (size.width == 0 or size.height == 0) return null;
        const span = self.spanOf(size.width, size.height);
        const dc: u16 = @intCast(@min(std.math.maxInt(u16), span.cols));
        const dr: u16 = @intCast(@min(std.math.maxInt(u16), span.rows));
        var next = cursor;
        next.row = @min(rows - 1, cursor.row +| dr);
        next.col = @min(cols - 1, cursor.col +| dc);
        return next;
    }
};

pub fn decode(allocator: std.mem.Allocator, cmd: Command) error{InvalidImage}!Bitmap {
    if (cmd.payload.len == 0) return error.InvalidImage;
    const raw = loadPayload(allocator, cmd) catch return error.InvalidImage;
    return decodeLoaded(allocator, raw, cmd);
}

/// Bound decompression by the declared pixel dimensions or encoded data size.
fn compressionSize(cmd: Command) error{InvalidImage}!usize {
    if (cmd.compression != 'z') return error.InvalidImage;
    const size: usize = switch (cmd.format) {
        24, 32 => blk: {
            if (cmd.width == 0 or cmd.height == 0 or cmd.width > max_dim or cmd.height > max_dim) return error.InvalidImage;
            break :blk @as(usize, cmd.width) * cmd.height * (cmd.format / 8);
        },
        else => cmd.data_size,
    };
    if (size == 0 or size > max_bytes) return error.InvalidImage;
    return size;
}

/// Takes ownership of `raw`, including on malformed or oversized zlib streams.
fn inflatePayload(allocator: std.mem.Allocator, raw: []u8, cmd: Command) error{InvalidImage}![]u8 {
    if (cmd.compression == 0) return raw;
    defer allocator.free(raw);
    const size = try compressionSize(cmd);
    // The std decoder reads container metadata; validate RFC 1950's header
    // check bits/dictionary flag and Adler-32 checksum here.
    if (raw.len < 6 or raw.len > max_bytes or std.mem.readInt(u16, raw[0..2], .big) % 31 != 0 or raw[1] & 0x20 != 0) return error.InvalidImage;
    const out = allocator.alloc(u8, size) catch return error.InvalidImage;
    errdefer allocator.free(out);
    var input: std.Io.Reader = .fixed(raw);
    var output: std.Io.Writer = .fixed(out);
    var decompressor: std.compress.flate.Decompress = .init(&input, .zlib, &.{});
    _ = decompressor.reader.streamRemaining(&output) catch return error.InvalidImage;
    if (output.end != size or input.seek != raw.len or
        std.hash.Adler32.hash(out) != decompressor.container_metadata.zlib.adler) return error.InvalidImage;
    return out;
}

/// Calls `probe(bytes, whole, w, h)` (1 ok, 0 invalid, -1 needs more) on
/// growing base64-decoded prefixes of `data`, so a header near the start
/// never costs decoding the whole payload.
fn probeB64Prefix(allocator: std.mem.Allocator, data: []const u8, w: *u32, h: *u32, comptime probe: fn ([]const u8, bool, *u32, *u32) i32) bool {
    var limit: usize = 4096; // Multiples of 4: whole base64 quanta.
    while (true) {
        // Whitespace shifts quanta; just decode everything then.
        const whole = data.len <= limit or std.mem.indexOfAny(u8, data[0..limit], " \n\r\t") != null;
        const bytes = CtlString.decodeBase64(allocator, if (whole) data else data[0..limit]) orelse return false;
        defer allocator.free(bytes);
        const r = probe(bytes, whole, w, h);
        if (r != -1 or whole) return r == 1;
        limit *|= 16;
    }
}


/// Width and height of an encoded image (PNG incl. Apple CgBI, JPEG, GIF)
/// from its header alone.
fn encodedSize(allocator: std.mem.Allocator, data: []const u8, b64: bool, w: *u32, h: *u32) bool {
    if (!b64) return ImageCodec.info(data, true, w, h) == 1;
    return probeB64Prefix(allocator, data, w, h, ImageCodec.info);
}

fn inflatedPngProbe(bytes: []const u8, whole: bool, w: *u32, h: *u32) i32 {
    if (bytes.len < 2) return if (whole) 0 else -1;
    if (std.mem.readInt(u16, bytes[0..2], .big) % 31 != 0 or bytes[1] & 0x20 != 0) return 0;
    var input: std.Io.Reader = .fixed(bytes);
    var window: [std.compress.flate.max_window_len]u8 = undefined;
    var decompressor: std.compress.flate.Decompress = .init(&input, .zlib, &window);
    var head: [33]u8 = undefined;
    decompressor.reader.readSliceAll(&head) catch return if (whole) 0 else -1;
    return if (pngSize(&head, false, w, h)) 1 else 0;
}

/// Width and height of a zlib-compressed PNG, inflating only its IHDR.
fn inflatedPngSize(allocator: std.mem.Allocator, data: []const u8, b64: bool, w: *u32, h: *u32) bool {
    if (!b64) return inflatedPngProbe(data, true, w, h) == 1;
    return probeB64Prefix(allocator, data, w, h, inflatedPngProbe);
}

/// Width and height from a PNG IHDR at the start of `data`.
fn pngSize(data: []const u8, b64: bool, w: *u32, h: *u32) bool {
    var head: [33]u8 = undefined;
    const bytes: []const u8 = if (b64) blk: {
        if (data.len < 44) return false;
        std.base64.standard.Decoder.decode(&head, data[0..44]) catch return false;
        break :blk &head;
    } else data;
    if (bytes.len < 24 or !std.mem.eql(u8, bytes[0..8], "\x89PNG\r\n\x1a\n") or !std.mem.eql(u8, bytes[12..16], "IHDR")) return false;
    const pw = std.mem.readInt(u32, bytes[16..20], .big);
    const ph = std.mem.readInt(u32, bytes[20..24], .big);
    if (pw == 0 or ph == 0 or pw > ImageCodec.max_dimension or ph > ImageCodec.max_dimension) return false;
    w.* = pw;
    h.* = ph;
    return true;
}

/// Pixels from a loaded payload (takes ownership, inflating when requested).
fn decodeLoaded(allocator: std.mem.Allocator, payload: []u8, cmd: Command) error{InvalidImage}!Bitmap {
    const raw = try inflatePayload(allocator, payload, cmd);
    errdefer allocator.free(raw);
    if (raw.len == 0 or raw.len > max_bytes) return error.InvalidImage;
    if (ImageCodec.isEncoded(raw) or cmd.format == 100) {
        const bmp = decodeEncoded(allocator, raw) catch return error.InvalidImage;
        allocator.free(raw);
        return bmp;
    }
    switch (cmd.format) {
        24 => {
            const w = cmd.width;
            const h = cmd.height;
            if (w == 0 or h == 0 or w > max_dim or h > max_dim) return error.InvalidImage;
            if (raw.len < @as(usize, w) * @as(usize, h) * 3) return error.InvalidImage;
            const rgba = rgbToRgba(allocator, raw, w, h) catch return error.InvalidImage;
            allocator.free(raw);
            return .{ .width = w, .height = h, .rgba = rgba };
        },
        32 => {
            const w = cmd.width;
            const h = cmd.height;
            if (w == 0 or h == 0 or w > max_dim or h > max_dim) return error.InvalidImage;
            if (raw.len < @as(usize, w) * @as(usize, h) * 4) return error.InvalidImage;
            const n = @as(usize, w) * @as(usize, h) * 4;
            if (raw.len == n) return .{ .width = w, .height = h, .rgba = raw };
            const rgba = allocator.dupe(u8, raw[0..n]) catch return error.InvalidImage;
            allocator.free(raw);
            return .{ .width = w, .height = h, .rgba = rgba };
        },
        else => return error.InvalidImage,
    }
}

// Temporary files are unlinked only in trusted, directly named temporary
// directories and only when their basename contains the protocol marker.
// Restricting this to a single path component also rules out traversal and
// path traversal through the supplied filename.
const TempName = struct { dir: []const u8, name: []const u8 };

fn tempInDir(path: []const u8, dir_raw: []const u8) ?TempName {
    const dir = std.mem.trimEnd(u8, dir_raw, "/");
    if (dir.len == 0 or dir[0] != '/' or std.mem.indexOfScalar(u8, dir, 0) != null) return null;
    var parts = std.mem.splitScalar(u8, dir[1..], '/');
    while (parts.next()) |part| {
        if (part.len == 0 or std.mem.eql(u8, part, ".") or std.mem.eql(u8, part, "..")) return null;
    }
    if (path.len <= dir.len or !std.mem.startsWith(u8, path, dir) or path[dir.len] != '/') return null;
    const name = path[dir.len + 1 ..];
    if (name.len == 0 or std.mem.indexOfScalar(u8, name, '/') != null or
        std.mem.indexOf(u8, name, "tty-graphics-protocol") == null) return null;
    return .{ .dir = dir, .name = name };
}

fn tempName(path: []const u8) ?TempName {
    for ([_][]const u8{ "/tmp", "/var/tmp", "/dev/shm" }) |dir| {
        if (tempInDir(path, dir)) |result| return result;
    }
    if (@import("env.zig").get("TMPDIR")) |dir| return tempInDir(path, dir);
    return null;
}

fn toZ(path: []const u8, buf: []u8) ?[:0]u8 {
    if (path.len == 0 or path.len >= buf.len or std.mem.indexOfScalar(u8, path, 0) != null) return null;
    @memcpy(buf[0..path.len], path);
    buf[path.len] = 0;
    return buf[0..path.len :0];
}

fn regularFd(fd: i32) bool {
    var info: std.os.linux.Statx = undefined;
    const rc = std.os.linux.statx(fd, "", std.os.linux.AT.EMPTY_PATH, .{ .TYPE = true }, &info);
    return std.os.linux.errno(rc) == .SUCCESS and info.mask.TYPE and std.os.linux.S.ISREG(info.mode);
}

fn openRegularAt(dirfd: i32, path: []const u8, nofollow: bool) ?i32 {
    var buf: [std.fs.max_path_bytes]u8 = undefined;
    const z = toZ(path, &buf) orelse return null;
    // O_PATH does not open a device or FIFO for I/O. Inspect the object first,
    // then reopen that exact descriptor through procfs, not the mutable path.
    const rc = std.os.linux.openat(dirfd, z.ptr, .{ .PATH = true, .CLOEXEC = true, .NOFOLLOW = nofollow }, 0);
    if (std.os.linux.errno(rc) != .SUCCESS) return null;
    const pathfd: i32 = @intCast(rc);
    defer _ = std.os.linux.close(pathfd);
    if (!regularFd(pathfd)) return null;
    var proc_buf: [64]u8 = undefined;
    const proc_path = std.fmt.bufPrint(&proc_buf, "/proc/self/fd/{d}", .{pathfd}) catch return null;
    var proc_zbuf: [64]u8 = undefined;
    const proc_z = toZ(proc_path, &proc_zbuf) orelse return null;
    const read_rc = std.os.linux.open(proc_z.ptr, .{ .ACCMODE = .RDONLY, .NONBLOCK = true, .NOCTTY = true, .CLOEXEC = true }, 0);
    if (std.os.linux.errno(read_rc) != .SUCCESS) return null;
    const fd: i32 = @intCast(read_rc);
    if (!regularFd(fd)) {
        _ = std.os.linux.close(fd);
        return null;
    }
    return fd;
}

fn openRegular(path: []const u8, nofollow: bool) ?i32 {
    return openRegularAt(std.os.linux.AT.FDCWD, path, nofollow);
}

fn loadPayload(allocator: std.mem.Allocator, cmd: Command) error{InvalidImage}![]u8 {
    switch (cmd.transmission) {
        'd' => return CtlString.decodeBase64(allocator, cmd.payload) orelse error.InvalidImage,
        'f', 't' => {
            if (@import("builtin").os.tag != .linux) return error.InvalidImage;
            const path_raw = CtlString.decodeBase64(allocator, cmd.payload) orelse return error.InvalidImage;
            defer allocator.free(path_raw);
            const path = std.mem.trim(u8, path_raw, " \t\r\n");
            if (cmd.transmission == 't') {
                const temp = tempName(path) orelse return error.InvalidImage;
                var dir_buf: [std.fs.max_path_bytes]u8 = undefined;
                const dir_path = toZ(temp.dir, &dir_buf) orelse return error.InvalidImage;
                const dir_rc = std.os.linux.open(dir_path.ptr, .{ .PATH = true, .DIRECTORY = true, .NOFOLLOW = true, .CLOEXEC = true }, 0);
                if (std.os.linux.errno(dir_rc) != .SUCCESS) return error.InvalidImage;
                const dirfd: i32 = @intCast(dir_rc);
                defer _ = std.os.linux.close(dirfd);
                const fd = openRegularAt(dirfd, temp.name, true) orelse return error.InvalidImage;
                defer _ = std.os.linux.close(fd);
                const data = try readFd(allocator, fd);
                var buf: [std.fs.max_path_bytes]u8 = undefined;
                if (toZ(temp.name, &buf)) |name| {
                    var opened: std.os.linux.Statx = undefined;
                    var named: std.os.linux.Statx = undefined;
                    const mask: std.os.linux.STATX = .{ .TYPE = true, .INO = true };
                    const a = std.os.linux.statx(fd, "", std.os.linux.AT.EMPTY_PATH, mask, &opened);
                    const b = std.os.linux.statx(dirfd, name.ptr, std.os.linux.AT.SYMLINK_NOFOLLOW, mask, &named);
                    if (std.os.linux.errno(a) == .SUCCESS and std.os.linux.errno(b) == .SUCCESS and
                        opened.mask.INO and named.mask.INO and named.mask.TYPE and std.os.linux.S.ISREG(named.mode) and
                        opened.ino == named.ino and opened.dev_major == named.dev_major and opened.dev_minor == named.dev_minor)
                        _ = std.os.linux.unlinkat(dirfd, name.ptr, 0);
                }
                return data;
            }
            const fd = openRegular(path, false) orelse return error.InvalidImage;
            defer _ = std.os.linux.close(fd);
            const data = try readFd(allocator, fd);
            return data;
        },
        else => return error.InvalidImage,
    }
}

fn payloadPathExists(allocator: std.mem.Allocator, payload: []const u8) bool {
    if (@import("builtin").os.tag != .linux) return false;
    const path_raw = CtlString.decodeBase64(allocator, payload) orelse return false;
    defer allocator.free(path_raw);
    const path = std.mem.trim(u8, path_raw, " \t\r\n");
    const fd = openRegular(path, false) orelse return false;
    _ = std.os.linux.close(fd);
    return true;
}

fn readFd(allocator: std.mem.Allocator, fd: i32) error{InvalidImage}![]u8 {
    var out: std.ArrayList(u8) = .empty;
    errdefer out.deinit(allocator);
    var chunk: [4096]u8 = undefined;
    while (true) {
        const k = std.os.linux.read(fd, &chunk, chunk.len);
        if (std.os.linux.errno(k) != .SUCCESS) return error.InvalidImage;
        if (k == 0) break;
        if (k > max_bytes - out.items.len) return error.InvalidImage;
        out.appendSlice(allocator, chunk[0..k]) catch return error.InvalidImage;
    }
    if (out.items.len == 0) return error.InvalidImage;
    return out.toOwnedSlice(allocator) catch return error.InvalidImage;
}

fn rgbToRgba(allocator: std.mem.Allocator, rgb: []const u8, w: u32, h: u32) error{InvalidImage}![]u8 {
    const n = @as(usize, w) * @as(usize, h);
    const rgba = allocator.alloc(u8, n * 4) catch return error.InvalidImage;
    var i: usize = 0;
    while (i < n) : (i += 1) {
        rgba[i * 4 + 0] = rgb[i * 3 + 0];
        rgba[i * 4 + 1] = rgb[i * 3 + 1];
        rgba[i * 4 + 2] = rgb[i * 3 + 2];
        rgba[i * 4 + 3] = 255;
    }
    return rgba;
}

fn decodeEncoded(allocator: std.mem.Allocator, data: []const u8) error{InvalidImage}!Bitmap {
    const decoded = ImageCodec.decode(data) orelse return error.InvalidImage;
    defer decoded.deinit();
    const rgba = allocator.dupe(u8, decoded.rgba) catch return error.InvalidImage;
    return .{ .width = decoded.width, .height = decoded.height, .rgba = rgba };
}

test "parse transmit" {
    const cmd = parse("\x1b_Ga=T,f=24,i=3,o=z,S=69;QQ\x1b\\").?;
    try std.testing.expectEqual(@as(u8, 'T'), cmd.action);
    try std.testing.expectEqual(@as(u32, 3), cmd.id);
    try std.testing.expectEqual(@as(u32, 24), cmd.format);
    try std.testing.expectEqual(@as(u8, 'z'), cmd.compression);
    try std.testing.expectEqual(@as(u32, 69), cmd.data_size);
    try std.testing.expectEqualStrings("QQ", cmd.payload);
    try std.testing.expect(!cmd.more);
}

test "decode rgb 1x1" {
    const gpa = std.testing.allocator;
    const cmd = parse("a=T,f=24,s=1,v=1;/wAA").?;
    const bmp = try decode(gpa, cmd);
    defer gpa.free(bmp.rgba);
    try std.testing.expectEqual(@as(u32, 1), bmp.width);
    try std.testing.expectEqual(@as(u32, 1), bmp.height);
    try std.testing.expectEqual(@as(u8, 255), bmp.rgba[0]);
    try std.testing.expectEqual(@as(u8, 0), bmp.rgba[1]);
    try std.testing.expectEqual(@as(u8, 0), bmp.rgba[2]);
    try std.testing.expectEqual(@as(u8, 255), bmp.rgba[3]);
}

const png_1x1_b64 = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";

// ImageMagick 2x1 fixtures: red JPEG (q100, 4:4:4) and green GIF.
const jpeg_2x1_b64 = "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQH/2wBDAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQH/wAARCAABAAIDAREAAhEBAxEB/8QAFAABAAAAAAAAAAAAAAAAAAAACf/EABQQAQAAAAAAAAAAAAAAAAAAAAD/xAAVAQEBAAAAAAAAAAAAAAAAAAAJCv/EABQRAQAAAAAAAAAAAAAAAAAAAAD/2gAMAwEAAhEDEQA/ABfFOv4f/9k=";
const gif_2x1_b64 = "R0lGODlhAgABAPAAAAD/AAAAACH5BAAAAAAALAAAAAACAAEAAAICBAoAOw==";
// Apple CgBI 2x1 (raw DEFLATE split over two IDATs, BGRA premultiplied):
// opaque red, then green at alpha 128.
const cgbi_2x1_b64 = "iVBORw0KGgoAAAAEQ2dCSVAAIAYsuHdmAAAADUlIRFIAAAACAAAAAQgGAAAA9CJ/igAAAANJREFUY2BgmxQxJAAAAAhJREFU+P+foYGhAQBlw92wAAAAAElFTkSuQmCC";

test "wuffs decodes png jpeg and gif to rgba" {
    const gpa = std.testing.allocator;
    const cases = [_]struct { b64: []const u8, w: u32, rgb: [3]u8 }{
        .{ .b64 = png_1x1_b64, .w = 1, .rgb = .{ 255, 0, 0 } },
        .{ .b64 = jpeg_2x1_b64, .w = 2, .rgb = .{ 254, 0, 0 } },
        .{ .b64 = gif_2x1_b64, .w = 2, .rgb = .{ 0, 255, 0 } },
        // A bad IDAT CRC is accepted, as stb_image did.
        .{ .b64 = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQA2/pLvAAAAAElFTkSuQmCC", .w = 1, .rgb = .{ 255, 0, 0 } },
    };
    for (cases) |case| {
        const raw = CtlString.decodeBase64(gpa, case.b64) orelse return error.TestUnexpectedResult;
        defer gpa.free(raw);
        const bmp = try decodeEncoded(gpa, raw);
        defer gpa.free(bmp.rgba);
        try std.testing.expectEqual(case.w, bmp.width);
        try std.testing.expectEqual(@as(u32, 1), bmp.height);
        var i: usize = 0;
        while (i < bmp.rgba.len) : (i += 4) {
            for (0..3) |ch| try std.testing.expect(@abs(@as(i16, bmp.rgba[i + ch]) - case.rgb[ch]) <= 2);
            try std.testing.expectEqual(@as(u8, 255), bmp.rgba[i + 3]);
        }
    }
    try std.testing.expectError(error.InvalidImage, decodeEncoded(gpa, "not an image"));
    // 2x1 GIF whose 1x1 red frame leaves the green background showing.
    const raw = CtlString.decodeBase64(gpa, "R0lGODlhAgABAIABAP8AAAD/ACwAAAAAAQABAAACAkQBADs=") orelse return error.TestUnexpectedResult;
    defer gpa.free(raw);
    const bmp = try decodeEncoded(gpa, raw);
    defer gpa.free(bmp.rgba);
    try std.testing.expectEqualSlices(u8, &.{ 255, 0, 0, 255, 0, 255, 0, 255 }, bmp.rgba);
}

test "wuffs decodes apple cgbi pngs and jpegs missing their end marker" {
    const gpa = std.testing.allocator;
    const cgbi = CtlString.decodeBase64(gpa, cgbi_2x1_b64) orelse return error.TestUnexpectedResult;
    defer gpa.free(cgbi);
    const a = try decodeEncoded(gpa, cgbi);
    defer gpa.free(a.rgba);
    try std.testing.expectEqualSlices(u8, &.{ 255, 0, 0, 255, 0, 255, 0, 128 }, a.rgba);
    const jpeg = CtlString.decodeBase64(gpa, jpeg_2x1_b64) orelse return error.TestUnexpectedResult;
    defer gpa.free(jpeg);
    try std.testing.expect(std.mem.endsWith(u8, jpeg, "\xff\xd9"));
    const b = try decodeEncoded(gpa, jpeg[0 .. jpeg.len - 2]);
    defer gpa.free(b.rgba);
    try std.testing.expectEqual(@as(u32, 2), b.width);
    try std.testing.expect(b.rgba[0] > 250 and b.rgba[1] < 5 and b.rgba[3] == 255);
}

test "encoded uploads read only their header; pixels wait for the first draw" {
    const gpa = std.testing.allocator;
    // A JPEG whose SOF sits past the first base64 probe (big COM segment).
    const jpeg = CtlString.decodeBase64(gpa, jpeg_2x1_b64) orelse return error.TestUnexpectedResult;
    defer gpa.free(jpeg);
    const padded = try gpa.alloc(u8, jpeg.len + 4 + 12000);
    defer gpa.free(padded);
    @memcpy(padded[0..2], jpeg[0..2]);
    @memcpy(padded[2..4], "\xff\xfe");
    std.mem.writeInt(u16, padded[4..6], 12002, .big);
    @memset(padded[6 .. 6 + 12000], 'x');
    @memcpy(padded[6 + 12000 ..], jpeg[2..]);
    const enc = std.base64.standard.Encoder;
    const big_b64 = try gpa.alloc(u8, enc.calcSize(padded.len));
    defer gpa.free(big_b64);
    _ = enc.encode(big_b64, padded);
    const big_seq = try std.mem.concat(gpa, u8, &.{ "\x1b_Ga=T,f=100,i=4,q=2;", big_b64, "\x1b\\" });
    defer gpa.free(big_seq);

    var store = Store.init(gpa);
    defer store.deinit();
    const seqs = [_][]const u8{
        "\x1b_Ga=T,f=100,i=1,q=2;" ++ jpeg_2x1_b64 ++ "\x1b\\",
        "\x1b_Ga=T,f=100,i=2,q=2;" ++ gif_2x1_b64 ++ "\x1b\\",
        "\x1b_Ga=T,f=100,i=3,q=2;" ++ cgbi_2x1_b64 ++ "\x1b\\",
        big_seq,
        "\x1b_Ga=T,f=100,o=z,S=69,i=5,q=2;" ++ zlib_png_b64 ++ "\x1b\\",
    };
    for (seqs, 0..) |seq, k| _ = store.feed(seq, .{ .row = @intCast(k) }, 8, 8, 0, .{});
    for (1..6) |id| {
        const img = store.find(@intCast(id)).?;
        // Dimensions known, nothing decoded or inflated yet.
        try std.testing.expect(img.pending != null);
        try std.testing.expectEqual(@as(usize, 0), img.rgba.len);
        try std.testing.expect(img.width > 0 and img.height > 0);
    }
    try std.testing.expectEqual(@as(u8, 'z'), store.find(5).?.pending.?.compression);
    try std.testing.expectEqual(@as(u32, 2), store.find(4).?.width);
    store.decodeVisible(0, 0, 8);
    for (1..6) |id| {
        const img = store.find(@intCast(id)).?;
        try std.testing.expect(img.pending == null);
        try std.testing.expectEqual(@as(usize, @as(usize, img.width) * img.height * 4), img.rgba.len);
    }
}
// Python zlib.compress fixtures, independent of the decoder under test.
const zlib_rgb_b64 = "eJz7z8AAAAMAAQA=";
const zlib_rgba_b64 = "eJz7z8DQAAAEgAGA";
const zlib_png_b64 = "eJzrDPBz5+WS4mJgYOD19HAJAtKMIMzBBCQnlAffA1I8ni6OIRVzkn+cP8DAwMzIyHDy36T3QHEGT1c/l3VOCU0Azm0QjQ==";

test "decode zlib compressed RGB RGBA and PNG" {
    const gpa = std.testing.allocator;
    for ([_][]const u8{
        "f=24,s=1,v=1,o=z;" ++ zlib_rgb_b64,
        "f=32,s=1,v=1,o=z;" ++ zlib_rgba_b64,
        "f=100,o=z,S=69;" ++ zlib_png_b64,
        // Stored DEFLATE blocks and alternative zlib compression levels.
        "f=32,s=1,v=1,o=z;eAEBBAD7//8AAIAEgAGA",
        "f=32,s=1,v=1,o=z;eAH7z8DQAAAEgAGA",
        "f=32,s=1,v=1,o=z;eNr7z8DQAAAEgAGA",
    }) |seq| {
        const cmd = parse(seq).?;
        const bmp = try decode(gpa, cmd);
        defer gpa.free(bmp.rgba);
        try std.testing.expectEqual(@as(u32, 1), bmp.width);
        try std.testing.expectEqual(@as(u32, 1), bmp.height);
        try std.testing.expectEqualSlices(u8, &.{ 255, 0, 0, if (cmd.format == 32) 128 else 255 }, bmp.rgba);
    }
}

test "zlib dynamic blocks decode beyond the DEFLATE history window" {
    // 128x256 repetitions of RGBA (255, 0, 0, 128), compressed by Python zlib.
    const payload = "eJztwwENAAAMAiCjv7k+CGw0uaqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqr+ATOmizI=";
    const bmp = try decode(std.testing.allocator, parse("f=32,s=128,v=256,o=z;" ++ payload).?);
    defer std.testing.allocator.free(bmp.rgba);
    try std.testing.expectEqual(@as(usize, 128 * 256 * 4), bmp.rgba.len);
    var i: usize = 0;
    while (i < bmp.rgba.len) : (i += 4) try std.testing.expectEqualSlices(u8, &.{ 255, 0, 0, 128 }, bmp.rgba[i..][0..4]);
}

test "zlib compression rejects corrupt truncated oversized and unsupported data" {
    const gpa = std.testing.allocator;
    const valid = CtlString.decodeBase64(gpa, zlib_rgba_b64) orelse return error.TestUnexpectedResult;
    defer gpa.free(valid);
    const cmd: Command = .{ .compression = 'z', .width = 1, .height = 1 };
    for (0..valid.len) |len| {
        try std.testing.expectError(error.InvalidImage, inflatePayload(gpa, try gpa.dupe(u8, valid[0..len]), cmd));
    }
    // The zlib header check bits, deflate method/window, dictionary flag,
    // block encoding and Adler-32 footer must all be validated.
    for ([_]usize{ 0, 1, 2, valid.len - 1 }) |at| {
        const bad = try gpa.dupe(u8, valid);
        bad[at] ^= 1;
        try std.testing.expectError(error.InvalidImage, inflatePayload(gpa, bad, cmd));
    }
    const dictionary = try gpa.dupe(u8, valid);
    dictionary[1] = 0xbb; // Valid check bits with FDICT set.
    try std.testing.expectError(error.InvalidImage, inflatePayload(gpa, dictionary, cmd));
    const trailing = try gpa.alloc(u8, valid.len + 1);
    @memcpy(trailing[0..valid.len], valid);
    trailing[valid.len] = 0;
    try std.testing.expectError(error.InvalidImage, inflatePayload(gpa, trailing, cmd));
    for ([_][]const u8{
        "f=24,s=1,v=1,o=z;" ++ zlib_rgba_b64, // Expands beyond declared pixels.
        "f=32,s=2,v=1,o=z;" ++ zlib_rgba_b64, // Too few pixels.
        "f=32,s=10000,v=10000,o=z;" ++ zlib_rgba_b64,
        "f=32,s=10001,v=1,o=z;" ++ zlib_rgba_b64,
        "f=32,o=z;" ++ zlib_rgba_b64,
        "f=32,s=1,v=1,o=x;" ++ zlib_rgba_b64,
        "f=100,o=z;" ++ zlib_png_b64,
        "f=100,o=z,S=68;" ++ zlib_png_b64,
        "f=100,o=z,S=70;" ++ zlib_png_b64,
        "f=100,o=z,S=335544321;" ++ zlib_png_b64,
    }) |seq| try std.testing.expectError(error.InvalidImage, decode(gpa, parse(seq).?));
}

test "async decode installs the same pixels as sync decode" {
    const gpa = std.testing.allocator;
    const seqs = [_][]const u8{
        "\x1b_Ga=T,f=100,i=1,q=2;" ++ png_1x1_b64 ++ "\x1b\\",
        "\x1b_Ga=T,f=32,s=1,v=1,o=z,i=2,q=2;" ++ zlib_rgba_b64 ++ "\x1b\\",
        "\x1b_Ga=T,f=24,s=1,v=1,i=3,q=2;/wAA\x1b\\",
    };
    var sync = Store.init(gpa);
    defer sync.deinit();
    var async_store = Store.init(gpa);
    defer async_store.deinit();
    async_store.async_decode = true;
    for (seqs, 0..) |seq, row| {
        _ = sync.feed(seq, .{ .row = @intCast(row) }, 8, 4, 0, .{});
        _ = async_store.feed(seq, .{ .row = @intCast(row) }, 8, 4, 0, .{});
    }
    sync.decodeVisible(0, 0, 4);
    async_store.decodeVisible(0, 0, 4);
    for (async_store.images.items) |img| {
        // Nothing drawable until collected; never decoded twice.
        try std.testing.expect(img.pending == null);
    }
    try std.testing.expect(async_store.finishDecodes());
    try std.testing.expectEqual(@as(usize, 0), async_store.jobs.items.len);
    try std.testing.expectEqual(sync.images.items.len, async_store.images.items.len);
    for (sync.images.items) |want| {
        const got = async_store.find(want.id).?;
        try std.testing.expectEqual(want.width, got.width);
        try std.testing.expectEqual(want.height, got.height);
        try std.testing.expectEqualSlices(u8, want.rgba, got.rgba);
    }
}

test "async decode results for deleted or replaced images are discarded" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    store.async_decode = true;
    // Deleted while decoding: the result is dropped (and freed).
    _ = store.feed("\x1b_Ga=T,f=100,i=5,q=2;" ++ png_1x1_b64 ++ "\x1b\\", .{}, 8, 4, 0, .{});
    store.decodeVisible(0, 0, 4);
    _ = store.feed("\x1b_Ga=d,d=I,i=5,q=2;\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expect(store.find(5) == null);
    // Still reports the finished job: its slot is free for pending images.
    try std.testing.expect(store.finishDecodes());
    try std.testing.expect(store.find(5) == null);
    // Replaced while decoding: the old pixels never land on the new image.
    _ = store.feed("\x1b_Ga=T,f=24,s=1,v=1,i=6,q=2;/wAA\x1b\\", .{}, 8, 4, 0, .{});
    store.decodeVisible(0, 0, 4);
    _ = store.feed("\x1b_Ga=T,f=24,s=1,v=1,i=6,q=2;AP8A\x1b\\", .{}, 8, 4, 0, .{});
    _ = store.finishDecodes();
    store.decodeVisible(0, 0, 4);
    _ = store.finishDecodes();
    const img = store.find(6).?;
    try std.testing.expectEqualSlices(u8, &.{ 0, 255, 0, 255 }, img.rgba);
    // Undecodable data removes the image once its decode finishes.
    _ = store.feed("\x1b_Ga=T,f=100,i=7,q=2;" ++ png_1x1_b64[0..40] ++ "\x1b\\", .{}, 8, 4, 0, .{});
    store.decodeVisible(0, 0, 4);
    _ = store.finishDecodes();
    try std.testing.expect(store.find(7) == null);
    // All slots busy with images that are then deleted: the image left
    // pending still gets a redraw request, and decodes on the next pass.
    _ = store.feed("\x1b_Ga=d,d=A,q=2;\x1b\\", .{}, 8, 4, 0, .{});
    for (0..Store.max_jobs + 1) |k| {
        var seq_buf: [96]u8 = undefined;
        const seq = try std.fmt.bufPrint(&seq_buf, "\x1b_Ga=T,f=24,s=1,v=1,i={d},q=2;/wAA\x1b\\", .{20 + k});
        _ = store.feed(seq, .{ .row = @intCast(k % 4) }, 8, 4, 0, .{});
    }
    store.decodeVisible(0, 0, 4);
    const last: u32 = 20 + Store.max_jobs;
    try std.testing.expect(store.find(last).?.pending != null);
    for (0..Store.max_jobs) |k| {
        var seq_buf: [64]u8 = undefined;
        _ = store.feed(try std.fmt.bufPrint(&seq_buf, "\x1b_Ga=d,d=I,i={d},q=2;\x1b\\", .{20 + k}), .{}, 8, 4, 0, .{});
    }
    try std.testing.expect(store.finishDecodes());
    store.decodeVisible(0, 0, 4);
    _ = store.finishDecodes();
    try std.testing.expectEqualSlices(u8, &.{ 255, 0, 0, 255 }, store.find(last).?.rgba);
}

test "chunked zlib transfers retain compression and defer pixel decoding" {
    const gpa = std.testing.allocator;
    for ([_]struct { header: []const u8, payload: []const u8 }{
        .{ .header = "f=24,s=1,v=1", .payload = zlib_rgb_b64 },
        .{ .header = "f=32,s=1,v=1", .payload = zlib_rgba_b64 },
        .{ .header = "f=100,S=69", .payload = zlib_png_b64 },
    }) |fixture| {
        for (0..fixture.payload.len) |split| {
            var store = Store.init(gpa);
            defer store.deinit();
            var buf: [256]u8 = undefined;
            const first = try std.fmt.bufPrint(&buf, "a=T,{s},o=z,i=7,p=3,m=1;{s}", .{ fixture.header, fixture.payload[0..split] });
            _ = store.feed(first, .{}, 8, 8, 0, .{});
            try std.testing.expect(store.assembling);
            const last = try std.fmt.bufPrint(&buf, "m=0;{s}", .{fixture.payload[split..]});
            _ = store.feed(last, .{}, 8, 8, 0, .{});
            try std.testing.expect(!store.assembling);
            try std.testing.expectEqualStrings("\x1b_Gi=7,p=3;OK\x1b\\", store.reply[0..store.reply_len]);
            const img = store.find(7).?;
            try std.testing.expectEqual(@as(u32, 1), img.width);
            try std.testing.expectEqual(@as(u32, 1), img.height);
            try std.testing.expect(img.pending != null and img.rgba.len == 0);
            const cost = store.cacheBytes();
            store.decodeVisible(0, -10, 4);
            try std.testing.expect(store.find(7).?.pending != null);
            store.decodeVisible(0, 0, 4);
            try std.testing.expect(store.find(7).?.pending == null);
            try std.testing.expectEqualSlices(u8, &.{ 255, 0, 0, if (std.mem.startsWith(u8, fixture.header, "f=32")) 128 else 255 }, store.find(7).?.rgba);
            try std.testing.expectEqual(cost, store.cacheBytes());
        }
    }
}

test "invalid zlib uploads release owned buffers and recover" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    // Exercise handed-over buffers, where the payload is an interior slice.
    for ([_][]const u8{
        "f=100,o=z,S=69;AAAA",
        "f=100,o=z;" ++ zlib_png_b64,
        "f=32,o=z;" ++ zlib_rgba_b64,
        "f=32,s=1,v=1,o=x;" ++ zlib_rgba_b64,
    }) |seq| {
        const owned = try gpa.dupe(u8, seq);
        try std.testing.expectError(error.InvalidImage, store.load(parse(owned).?, owned));
    }
    _ = store.feed("a=T,f=32,s=1,v=1,o=z,i=7;AAAA", .{}, 8, 8, 0, .{});
    store.decodeVisible(0, 0, 4);
    try std.testing.expect(store.find(7) == null);
    try std.testing.expectEqual(@as(usize, 0), store.placements.items.len);
    _ = store.feed("a=T,f=32,s=1,v=1,o=z,i=7;" ++ zlib_rgba_b64, .{}, 8, 8, 0, .{});
    store.decodeVisible(0, 0, 4);
    try std.testing.expectEqualSlices(u8, &.{ 255, 0, 0, 128 }, store.find(7).?.rgba);
    _ = store.feed("a=q,o=x,i=8;", .{}, 8, 8, 0, .{});
    try std.testing.expectEqualStrings("\x1b_Gi=8;EINVAL:unsupported compression\x1b\\", store.reply[0..store.reply_len]);
}

test "zlib allocation failures release decoded and handed-over buffers" {
    const Checks = struct {
        fn decoding(allocator: std.mem.Allocator, seq: []const u8) !void {
            const bmp = decode(allocator, parse(seq).?) catch return error.OutOfMemory;
            defer allocator.free(bmp.rgba);
        }

        fn loading(allocator: std.mem.Allocator, seq: []const u8) !void {
            var store = Store.init(allocator);
            defer store.deinit();
            const owned = try allocator.dupe(u8, seq);
            const img = store.load(parse(owned).?, owned) catch return error.OutOfMemory;
            defer store.release(img);
        }
    };
    for ([_][]const u8{
        "f=24,s=1,v=1,o=z;" ++ zlib_rgb_b64,
        "f=32,s=1,v=1,o=z;" ++ zlib_rgba_b64,
        "f=100,S=69,o=z;" ++ zlib_png_b64,
    }) |seq| {
        try std.testing.checkAllAllocationFailures(std.testing.allocator, Checks.decoding, .{seq});
        try std.testing.checkAllAllocationFailures(std.testing.allocator, Checks.loading, .{seq});
    }
}

test "decode png 1x1" {
    const gpa = std.testing.allocator;
    const cmd = parse("a=T,f=100;" ++ png_1x1_b64).?;
    const bmp = try decode(gpa, cmd);
    defer gpa.free(bmp.rgba);
    try std.testing.expectEqual(@as(u32, 1), bmp.width);
    try std.testing.expectEqual(@as(u32, 1), bmp.height);
    try std.testing.expectEqual(@as(u8, 255), bmp.rgba[0]);
    try std.testing.expectEqual(@as(u8, 0), bmp.rgba[1]);
    try std.testing.expectEqual(@as(u8, 0), bmp.rgba[2]);
}

test "decode png without f=100" {
    const gpa = std.testing.allocator;
    const cmd = parse("a=T;" ++ png_1x1_b64).?;
    const bmp = try decode(gpa, cmd);
    defer gpa.free(bmp.rgba);
    try std.testing.expectEqual(@as(u32, 1), bmp.width);
    try std.testing.expectEqual(@as(u8, 255), bmp.rgba[0]);
}

test "natural-size graphics move the cursor from image and cell dimensions" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    const rgba: [32]u8 = @splat(255);
    var b64: [std.base64.standard.Encoder.calcSize(rgba.len)]u8 = undefined;
    _ = std.base64.standard.Encoder.encode(&b64, &rgba);
    var buf: [256]u8 = undefined;
    const seq = try std.fmt.bufPrint(&buf, "\x1b_Ga=T,f=32,s=4,v=2,i=7,q=2;{s}\x1b\\", .{b64});
    store.setCellSize(2, 1);
    const cursor = Cursor{ .row = 1, .col = 2 };
    const next = store.feed(seq, cursor, 20, 20, 0, .{}).cursor.?;
    try std.testing.expectEqual(@as(u16, 3), next.row);
    try std.testing.expectEqual(@as(u16, 4), next.col);
    try std.testing.expect(store.find(7).?.pending != null); // No decode required to move.
    try std.testing.expect(store.feed("\x1b_Ga=p,i=7,C=1,c=3,r=2;\x1b\\", cursor, 20, 20, 0, .{}).cursor == null);
    const scaled = store.feed("\x1b_Ga=p,i=7,c=3;\x1b\\", cursor, 20, 20, 0, .{}).cursor.?;
    try std.testing.expectEqual(@as(u16, 4), scaled.row); // 6 x 3 pixels, three rows.
    try std.testing.expectEqual(@as(u16, 5), scaled.col);
    const transmit = try std.fmt.bufPrint(&buf, "\x1b_Ga=t,f=32,s=4,v=2,i=8,q=2;{s}\x1b\\", .{b64});
    try std.testing.expect(store.feed(transmit, cursor, 20, 20, 0, .{}).cursor == null);
}

test "natural-size image lifetime uses its entire height" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    const pixels = try gpa.alloc(u8, 24);
    @memset(pixels, 255);
    store.setCellSize(1, 2);
    try std.testing.expect(store.placeImage(.{ .id = 0, .width = 1, .height = 6, .rgba = pixels }, .{}, 0));
    try std.testing.expectEqual(@as(u32, 3), store.placements.items[0].span_rows);
    store.expire(0, 1);
    store.expire(0, 2);
    try std.testing.expectEqual(@as(usize, 1), store.images.items.len);
    store.expire(0, 3);
    try std.testing.expectEqual(@as(usize, 0), store.images.items.len);
    try std.testing.expectEqual(@as(usize, 0), store.placements.items.len);
}

test "history clear keeps image pixels that still extend onto the screen" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    const pixels = try gpa.alloc(u8, 12);
    @memset(pixels, 255);
    try std.testing.expect(store.placeImage(.{ .id = 0, .width = 1, .height = 3, .rgba = pixels }, .{ .base = 99 }, 0));
    store.expire(0, 100);
    try std.testing.expectEqual(@as(usize, 1), store.placements.items.len);
    store.expire(0, 102);
    try std.testing.expectEqual(@as(usize, 0), store.placements.items.len);
    try std.testing.expectEqual(@as(usize, 0), store.images.items.len);
}

test "font metric changes update natural placement expiry bounds" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    const pixels = try gpa.alloc(u8, 24);
    @memset(pixels, 255);
    store.setCellSize(1, 2);
    try std.testing.expect(store.placeImage(.{ .id = 0, .width = 1, .height = 6, .rgba = pixels }, .{}, 0));
    store.setCellSize(1, 1);
    try std.testing.expectEqual(@as(u32, 6), store.placements.items[0].span_rows);
    store.expire(0, 3);
    try std.testing.expectEqual(@as(usize, 1), store.images.items.len);
    store.setCellSize(1, 3);
    store.expire(0, 2);
    try std.testing.expectEqual(@as(usize, 0), store.images.items.len);
}

test "single-axis placement sizing preserves source aspect ratio" {
    const img = Image{ .id = 1, .width = 4, .height = 2, .rgba = &.{} };
    var p = Placement{ .image_id = 1, .place_id = 0, .col = 0, .row = 0, .columns = 3, .rows = 0, .screen = 0 };
    const by_width = p.pixelSize(img, 2, 2);
    try std.testing.expectEqual(@as(u64, 6), by_width.width);
    try std.testing.expectEqual(@as(u64, 3), by_width.height);
    p.columns = 0;
    p.rows = 3;
    const by_height = p.pixelSize(img, 2, 2);
    try std.testing.expectEqual(@as(u64, 12), by_height.width);
    try std.testing.expectEqual(@as(u64, 6), by_height.height);
}

test "image cache has a byte quota and evicts unplaced data first" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    store.max_cache_bytes = 24;
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=1,C=1,q=2;/wAA/w==\x1b\\", .{}, 8, 4, 0, .{});
    var buf: [128]u8 = undefined;
    for (2..5) |id| {
        const seq = try std.fmt.bufPrint(&buf, "\x1b_Ga=t,f=32,s=1,v=1,i={d},q=2;/wAA/w==\x1b\\", .{id});
        _ = store.feed(seq, .{}, 8, 4, 0, .{});
        try std.testing.expect(store.cacheBytes() <= store.max_cache_bytes);
    }
    try std.testing.expect(store.find(1) != null); // Still has a placement.
    try std.testing.expect(store.find(2) == null); // Oldest unplaced cache entry.
    try std.testing.expect(store.find(3) != null and store.find(4) != null);
    store.decodeVisible(0, 0, 4);
    try std.testing.expect(store.cacheBytes() <= store.max_cache_bytes);
    try std.testing.expectEqual(@as(u8, 255), store.find(1).?.rgba[0]);
    _ = store.feed("\x1b_Ga=p,i=2;\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expect(std.mem.indexOf(u8, store.reply[0..store.reply_len], "ENOENT") != null);
}

test "a full placement table does not free a newly placed anonymous transmission" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=t,f=32,s=1,v=1,q=2;/wAA/w==\x1b\\", .{}, 8, 4, 0, .{});
    const anonymous = store.images.items[0].id;
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=7,C=1,q=2;/wAA/w==\x1b\\", .{}, 8, 4, 0, .{});
    for (1..max_placements) |_| _ = store.feed("\x1b_Ga=p,i=7,C=1,q=2;\x1b\\", .{}, 8, 4, 0, .{});
    var buf: [128]u8 = undefined;
    const seq = try std.fmt.bufPrint(&buf, "\x1b_Ga=p,i={d},C=1,q=2;\x1b\\", .{anonymous});
    _ = store.feed(seq, .{}, 8, 4, 0, .{});
    try std.testing.expect(store.find(anonymous) != null);
    try std.testing.expectEqual(max_placements, store.placements.items.len);
    try std.testing.expectEqual(anonymous, store.placements.items[max_placements - 1].image_id);
}

test "cache quota is independent of whether earlier frames decoded the data" {
    const gpa = std.testing.allocator;
    var stores = [_]Store{ Store.init(gpa), Store.init(gpa) };
    defer for (&stores) |*store| store.deinit();
    for (&stores) |*store| store.max_cache_bytes = 24;
    var buf: [128]u8 = undefined;
    for (1..6) |id| {
        for (&stores, 0..) |*store, version| {
            const image = try std.fmt.bufPrint(&buf, "\x1b_Ga=T,f=32,s=1,v=1,i={d},C=1,q=2;/wAA/w==\x1b\\", .{id});
            _ = store.feed(image, .{}, 8, 4, 0, .{});
            if (version == 0) store.decodeVisible(0, 0, 4);
            const del = try std.fmt.bufPrint(&buf, "\x1b_Ga=d,d=i,i={d},q=2;\x1b\\", .{id});
            _ = store.feed(del, .{}, 8, 4, 0, .{});
            try std.testing.expect(store.cacheBytes() <= store.max_cache_bytes);
        }
    }
    for (1..6) |id| try std.testing.expectEqual(stores[0].find(@intCast(id)) != null, stores[1].find(@intCast(id)) != null);
    try std.testing.expect(stores[0].find(1) == null);
    try std.testing.expect(stores[0].find(3) != null);
}

test "delete all visible preserves history alternate-screen placements and named data" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=1,C=1,q=2;/wAA/w==\x1b\\", .{ .row = 1, .base = 100 }, 8, 4, 0, .{});
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=2,C=1,q=2;/wAA/w==\x1b\\", .{ .base = 90 }, 8, 4, 0, .{});
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=3,C=1,q=2;/wAA/w==\x1b\\", .{ .base = 100 }, 8, 4, 1, .{});
    _ = store.feed("\x1b_Ga=d,d=a,q=2;\x1b\\", .{ .base = 100 }, 8, 4, 0, .{});
    try std.testing.expectEqual(@as(usize, 2), store.placements.items.len);
    try std.testing.expectEqual(@as(usize, 3), store.images.items.len);
    _ = store.feed("\x1b_Ga=p,i=1,C=1,q=2;\x1b\\", .{ .base = 100 }, 8, 4, 0, .{});
    try std.testing.expectEqual(@as(usize, 3), store.placements.items.len);
}

test "uppercase placement deletion keeps data while another placement references it" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=7,p=11,C=1,q=2;/wAA/w==\x1b\\", .{}, 8, 4, 0, .{});
    _ = store.feed("\x1b_Ga=p,i=7,p=22,C=1,q=2;\x1b\\", .{}, 8, 4, 1, .{});
    _ = store.feed("\x1b_Ga=d,d=I,i=7,p=11,q=2;\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expect(store.find(7) != null);
    try std.testing.expectEqual(@as(usize, 1), store.placements.items.len);
    _ = store.feed("\x1b_Ga=d,d=i,i=7,p=22,q=2;\x1b\\", .{}, 8, 4, 1, .{});
    try std.testing.expect(store.find(7) != null);
    _ = store.feed("\x1b_Ga=d,d=I,i=7,q=2;\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expect(store.find(7) == null);
}

test "point deletion intersects the image and unknown selectors are non-destructive" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=7,c=3,r=2,C=1,q=2;/wAA/w==\x1b\\", .{}, 8, 4, 0, .{});
    _ = store.feed("\x1b_Ga=d,d=?,q=2;\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expectEqual(@as(usize, 1), store.placements.items.len);
    _ = store.feed("\x1b_Ga=d,d=c,q=2;\x1b\\", .{ .row = 1, .col = 2 }, 8, 4, 0, .{});
    try std.testing.expectEqual(@as(usize, 0), store.placements.items.len);
    try std.testing.expect(store.find(7) != null);
    _ = store.feed("\x1b_Ga=p,i=7,c=3,r=2,C=1,q=2;\x1b\\", .{}, 8, 4, 0, .{});
    _ = store.feed("\x1b_Ga=d,d=p,x=3,y=2,q=2;\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expectEqual(@as(usize, 0), store.placements.items.len);
}

test "graphics deletion cancels an unfinished upload" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=t,f=32,s=1,v=1,i=7,m=1,q=2;/wAA\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expect(store.assembling);
    _ = store.feed("\x1b_Ga=d,d=i,i=7,q=2;\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expect(!store.assembling);
    try std.testing.expectEqual(@as(usize, 0), store.chunks.items.len);
}

test "chunked png transmit places" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    const mid = png_1x1_b64.len / 2;
    var buf: [256]u8 = undefined;
    const first = std.fmt.bufPrint(&buf, "\x1b_Ga=T,f=100,i=7,C=1,c=2,r=3,m=1;{s}\x1b\\", .{png_1x1_b64[0..mid]}) catch unreachable;
    try std.testing.expect(store.feed(first, .{}, 8, 8, 0, .{}).cursor == null);
    const second = std.fmt.bufPrint(&buf, "\x1b_Gm=0;{s}\x1b\\", .{png_1x1_b64[mid..]}) catch unreachable;
    try std.testing.expect(store.feed(second, .{}, 8, 8, 0, .{}).cursor == null);
    try std.testing.expectEqual(@as(usize, 1), store.images.items.len);
    try std.testing.expectEqual(@as(usize, 1), store.placements.items.len);
    try std.testing.expectEqual(@as(u32, 7), store.placements.items[0].image_id);
    try std.testing.expectEqual(@as(u32, 2), store.placements.items[0].columns);
    try std.testing.expectEqual(@as(u32, 3), store.placements.items[0].rows);
}

test "lowercase deletion retains named data and uppercase deletion frees it" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    const seq = "\x1b_Ga=T,f=100,i=4,C=1;" ++ png_1x1_b64 ++ "\x1b\\";
    _ = store.feed(seq, .{}, 8, 8, 0, .{});
    try std.testing.expectEqual(@as(usize, 1), store.images.items.len);
    try std.testing.expectEqual(@as(usize, 1), store.placements.items.len);
    _ = store.feed("\x1b_Ga=d,d=a,q=2\x1b\\", .{}, 8, 8, 0, .{});
    try std.testing.expectEqual(@as(usize, 1), store.images.items.len);
    try std.testing.expectEqual(@as(usize, 0), store.placements.items.len);
    _ = store.feed("\x1b_Ga=t,f=100,i=4,q=2;" ++ png_1x1_b64 ++ "\x1b\\", .{}, 8, 8, 0, .{});
    try std.testing.expectEqual(@as(usize, 1), store.images.items.len);
    _ = store.feed("\x1b_Ga=p,i=4,c=3,r=2,C=1\x1b\\", .{ .col = 1, .row = 1 }, 8, 8, 0, .{});
    try std.testing.expectEqual(@as(usize, 1), store.placements.items.len);
    try std.testing.expectEqual(@as(i32, 1), store.placements.items[0].col);
    _ = store.feed("\x1b_Ga=d,d=A,q=2\x1b\\", .{}, 8, 8, 0, .{});
    try std.testing.expectEqual(@as(usize, 0), store.images.items.len);
}

test "query direct replies ok" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=q,t=d,i=31;AAAA\x1b\\", .{}, 8, 8, 0, .{});
    try std.testing.expectEqualStrings("\x1b_Gi=31;OK\x1b\\", store.reply[0..store.reply_len]);
    try std.testing.expect(!store.dirty);
}

test "query unknown medium errors" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=q,t=s,i=2;AAAA\x1b\\", .{}, 8, 8, 0, .{});
    try std.testing.expect(std.mem.indexOf(u8, store.reply[0..store.reply_len], "EINVAL") != null);
}

test "placement replies include the requested image and placement ids" {
    var store = Store.init(std.testing.allocator);
    defer store.deinit();

    // tdf/kittage checks both ids for transmit-and-display and cached display.
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=7,p=1,C=1;/wAA/w==\x1b\\", .{}, 8, 8, 0, .{});
    try std.testing.expectEqualStrings("\x1b_Gi=7,p=1;OK\x1b\\", store.reply[0..store.reply_len]);
    _ = store.feed("\x1b_Ga=p,i=7,p=2,C=1\x1b\\", .{}, 8, 8, 0, .{});
    try std.testing.expectEqualStrings("\x1b_Gi=7,p=2;OK\x1b\\", store.reply[0..store.reply_len]);
    try std.testing.expectEqual(@as(usize, 2), store.placements.items.len);

    // Both success and error replies must retain the placement id.
    _ = store.feed("\x1b_Ga=p,i=8,p=4294967295\x1b\\", .{}, 8, 8, 0, .{});
    try std.testing.expectEqualStrings("\x1b_Gi=8,p=4294967295;ENOENT:image not found\x1b\\", store.reply[0..store.reply_len]);
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=9,p=3;\x1b\\", .{}, 8, 8, 0, .{});
    try std.testing.expectEqualStrings("\x1b_Gi=9,p=3;EINVAL:could not load image\x1b\\", store.reply[0..store.reply_len]);

    // Omitting p (or using p=0) keeps the image-only acknowledgement.
    for ([_][]const u8{ "a=p,i=7,C=1", "a=p,i=7,p=0,C=1" }) |seq| {
        _ = store.feed(seq, .{}, 8, 8, 0, .{});
        try std.testing.expectEqualStrings("\x1b_Gi=7;OK\x1b\\", store.reply[0..store.reply_len]);
    }
}

test "chunked placement replies retain ids and respect quiet mode" {
    var store = Store.init(std.testing.allocator);
    defer store.deinit();
    _ = store.feed("a=T,f=32,s=1,v=1,i=7,p=3,C=1,m=1;/wAA", .{}, 8, 8, 0, .{});
    try std.testing.expectEqual(@as(usize, 0), store.reply_len);
    _ = store.feed("m=0;/w==", .{}, 8, 8, 0, .{});
    try std.testing.expectEqualStrings("\x1b_Gi=7,p=3;OK\x1b\\", store.reply[0..store.reply_len]);

    _ = store.feed("a=p,i=7,p=3,C=1,q=1", .{}, 8, 8, 0, .{});
    try std.testing.expectEqual(@as(usize, 0), store.reply_len);
    _ = store.feed("a=p,i=8,p=3,q=1", .{}, 8, 8, 0, .{});
    try std.testing.expectEqualStrings("\x1b_Gi=8,p=3;ENOENT:image not found\x1b\\", store.reply[0..store.reply_len]);
    for ([_][]const u8{ "a=p,i=7,p=3,C=1,q=2", "a=p,i=8,p=3,q=2" }) |seq| {
        _ = store.feed(seq, .{}, 8, 8, 0, .{});
        try std.testing.expectEqual(@as(usize, 0), store.reply_len);
    }
}

test "file transmit places png" {
    if (@import("builtin").os.tag != .linux) return error.SkipZigTest;
    const gpa = std.testing.allocator;
    const raw = CtlString.decodeBase64(gpa, png_1x1_b64) orelse return error.TestUnexpectedResult;
    defer gpa.free(raw);
    const path = "/tmp/velocitty-kitty-test.png";
    {
        const rc = std.os.linux.open(path, .{ .ACCMODE = .WRONLY, .CREAT = true, .TRUNC = true }, 0o644);
        try std.testing.expectEqual(std.os.linux.E.SUCCESS, std.os.linux.errno(rc));
        const fd: i32 = @intCast(rc);
        defer _ = std.os.linux.close(fd);
        const w = std.os.linux.write(fd, raw.ptr, raw.len);
        try std.testing.expectEqual(std.os.linux.E.SUCCESS, std.os.linux.errno(w));
    }
    defer _ = std.os.linux.unlink(path);

    var b64_buf: [128]u8 = undefined;
    const n = std.base64.standard.Encoder.calcSize(path.len);
    _ = std.base64.standard.Encoder.encode(b64_buf[0..n], path);

    var seq_buf: [256]u8 = undefined;
    const seq = std.fmt.bufPrint(&seq_buf, "\x1b_Ga=T,f=100,t=f,i=9,C=1,c=1,r=1;{s}\x1b\\", .{b64_buf[0..n]}) catch unreachable;

    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed(seq, .{}, 8, 8, 0, .{});
    try std.testing.expectEqual(@as(usize, 1), store.images.items.len);
    try std.testing.expectEqual(@as(usize, 1), store.placements.items.len);
    try std.testing.expectEqualStrings("\x1b_Gi=9;OK\x1b\\", store.reply[0..store.reply_len]);
}

test "zlib file and temporary-file transfers decode image bytes rather than paths" {
    if (@import("builtin").os.tag != .linux) return error.SkipZigTest;
    const gpa = std.testing.allocator;
    const path = "/tmp/velocitty-tty-graphics-protocol-zlib-test";
    defer _ = std.os.linux.unlink(path);
    var path_b64: [std.base64.standard.Encoder.calcSize(path.len)]u8 = undefined;
    _ = std.base64.standard.Encoder.encode(&path_b64, path);
    for ([_]struct { header: []const u8, payload: []const u8, alpha: u8 }{
        .{ .header = "f=24,s=1,v=1", .payload = zlib_rgb_b64, .alpha = 255 },
        .{ .header = "f=32,s=1,v=1", .payload = zlib_rgba_b64, .alpha = 128 },
        .{ .header = "f=100,S=69", .payload = zlib_png_b64, .alpha = 255 },
    }) |fixture| {
        const raw = CtlString.decodeBase64(gpa, fixture.payload) orelse return error.TestUnexpectedResult;
        defer gpa.free(raw);
        for ([_]u8{ 'f', 't' }) |medium| {
            const rc = std.os.linux.open(path, .{ .ACCMODE = .WRONLY, .CREAT = true, .TRUNC = true }, 0o600);
            try std.testing.expectEqual(std.os.linux.E.SUCCESS, std.os.linux.errno(rc));
            const fd: i32 = @intCast(rc);
            const written = std.os.linux.write(fd, raw.ptr, raw.len);
            _ = std.os.linux.close(fd);
            try std.testing.expectEqual(raw.len, written);

            var store = Store.init(gpa);
            defer store.deinit();
            var buf: [256]u8 = undefined;
            const seq = try std.fmt.bufPrint(&buf, "a=T,{s},o=z,t={c},i=9;{s}", .{ fixture.header, medium, path_b64 });
            _ = store.feed(seq, .{}, 8, 8, 0, .{});
            try std.testing.expectEqualStrings("\x1b_Gi=9;OK\x1b\\", store.reply[0..store.reply_len]);
            try std.testing.expect(store.find(9).?.pending != null);
            store.decodeVisible(0, 0, 4);
            try std.testing.expectEqualSlices(u8, &.{ 255, 0, 0, fixture.alpha }, store.find(9).?.rgba);
            const exists = payloadPathExists(gpa, &path_b64);
            try std.testing.expectEqual(medium == 'f', exists);
        }
    }
}

test "multipart transfer cap discards through final chunk and recovers" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    store.max_transfer = 64 * 1024;
    const payload = try gpa.alloc(u8, store.max_transfer);
    defer gpa.free(payload);
    @memset(payload, 'A');
    const first = try std.fmt.allocPrint(gpa, "a=t,i=42,m=1;{s}", .{payload});
    defer gpa.free(first);
    _ = store.feed(first, .{}, 8, 8, 0, .{});
    try std.testing.expectEqual(store.max_transfer, store.chunks.items.len);
    _ = store.feed("m=1;AAAA", .{}, 8, 8, 0, .{});
    try std.testing.expect(!store.assembling and store.discarding);
    try std.testing.expectEqual(@as(usize, 0), store.chunks.items.len);
    try std.testing.expect(std.mem.indexOf(u8, store.reply[0..store.reply_len], "EINVAL") != null);
    _ = store.feed("m=0;AAAA", .{}, 8, 8, 0, .{});
    try std.testing.expect(!store.discarding);
    _ = store.feed("a=T,f=100,i=4,C=1;" ++ png_1x1_b64, .{}, 8, 8, 0, .{});
    try std.testing.expectEqual(@as(usize, 1), store.images.items.len);
}

test "file transfer rejects FIFO and unsafe temporary deletion" {
    if (@import("builtin").os.tag != .linux) return error.SkipZigTest;
    const gpa = std.testing.allocator;
    var ordinary_buf: [128]u8 = undefined;
    var fifo_buf: [128]u8 = undefined;
    var temp_buf: [128]u8 = undefined;
    var link_buf: [128]u8 = undefined;
    const pid = std.os.linux.getpid();
    const ordinary = try std.fmt.bufPrint(ordinary_buf[0 .. ordinary_buf.len - 1], "/tmp/velocitty-kitty-ordinary-{d}", .{pid});
    const fifo = try std.fmt.bufPrint(fifo_buf[0 .. fifo_buf.len - 1], "/tmp/velocitty-kitty-fifo-{d}", .{pid});
    const temp = try std.fmt.bufPrint(temp_buf[0 .. temp_buf.len - 1], "/tmp/tty-graphics-protocol-{d}", .{pid});
    const link = try std.fmt.bufPrint(link_buf[0 .. link_buf.len - 1], "/tmp/tty-graphics-protocol-link-{d}", .{pid});
    ordinary_buf[ordinary.len] = 0;
    const ordinary_z = ordinary_buf[0..ordinary.len :0];
    fifo_buf[fifo.len] = 0;
    const fifo_z = fifo_buf[0..fifo.len :0];
    temp_buf[temp.len] = 0;
    const temp_z = temp_buf[0..temp.len :0];
    link_buf[link.len] = 0;
    const link_z = link_buf[0..link.len :0];
    const rc = std.os.linux.open(ordinary_z.ptr, .{ .ACCMODE = .WRONLY, .CREAT = true, .EXCL = true }, 0o600);
    try std.testing.expectEqual(std.os.linux.E.SUCCESS, std.os.linux.errno(rc));
    defer _ = std.os.linux.unlink(ordinary_z.ptr);
    const fd: i32 = @intCast(rc);
    try std.testing.expectEqual(@as(usize, 4), std.os.linux.write(fd, "abcd", 4));
    _ = std.os.linux.close(fd);
    try std.testing.expectEqual(std.os.linux.E.SUCCESS, std.os.linux.errno(std.os.linux.mknod(fifo_z.ptr, std.os.linux.S.IFIFO | 0o600, 0)));
    defer _ = std.os.linux.unlink(fifo_z.ptr);
    try std.testing.expectEqual(std.os.linux.E.SUCCESS, std.os.linux.errno(std.os.linux.symlink(ordinary_z.ptr, link_z.ptr)));
    defer _ = std.os.linux.unlink(link_z.ptr);
    try std.testing.expect(openRegular(fifo, false) == null);
    try std.testing.expect(openRegular(link, true) == null);
    const followed = openRegular(link, false) orelse return error.TestUnexpectedResult;
    _ = std.os.linux.close(followed);
    for ([_][]const u8{ ordinary, fifo, link }) |path| {
        const encoded = try gpa.alloc(u8, std.base64.standard.Encoder.calcSize(path.len));
        defer gpa.free(encoded);
        _ = std.base64.standard.Encoder.encode(encoded, path);
        try std.testing.expectError(error.InvalidImage, loadPayload(gpa, .{ .transmission = 't', .payload = encoded }));
    }
    const check = openRegular(ordinary, false) orelse return error.TestUnexpectedResult;
    _ = std.os.linux.close(check);
    try std.testing.expect(tempName("/tmp/../etc/tty-graphics-protocol-x") == null);
    try std.testing.expect(tempName("/tmp/sub/tty-graphics-protocol-x") == null);
    const tmp_fd_rc = std.os.linux.open(temp_z.ptr, .{ .ACCMODE = .WRONLY, .CREAT = true, .EXCL = true }, 0o600);
    try std.testing.expectEqual(std.os.linux.E.SUCCESS, std.os.linux.errno(tmp_fd_rc));
    defer _ = std.os.linux.unlink(temp_z.ptr);
    const tmp_fd: i32 = @intCast(tmp_fd_rc);
    try std.testing.expectEqual(@as(usize, 4), std.os.linux.write(tmp_fd, "abcd", 4));
    _ = std.os.linux.close(tmp_fd);
    const encoded = try gpa.alloc(u8, std.base64.standard.Encoder.calcSize(temp.len));
    defer gpa.free(encoded);
    _ = std.base64.standard.Encoder.encode(encoded, temp);
    const data = try loadPayload(gpa, .{ .transmission = 't', .payload = encoded });
    defer gpa.free(data);
    try std.testing.expectEqualStrings("abcd", data);
    try std.testing.expect(openRegular(temp, false) == null);
}

extern "c" fn setenv(name: [*:0]const u8, value: [*:0]const u8, overwrite: c_int) c_int;
extern "c" fn unsetenv(name: [*:0]const u8) c_int;

test "temporary transfer honors absolute TMPDIR and anchors its directory" {
    if (@import("builtin").os.tag != .linux) return error.SkipZigTest;
    const allocator = std.testing.allocator;
    const old = if (std.c.getenv("TMPDIR")) |p| try allocator.dupeSentinel(u8, std.mem.span(p), 0) else null;
    defer if (old) |value| {
        _ = setenv("TMPDIR", value.ptr, 1);
        allocator.free(value);
    } else {
        _ = unsetenv("TMPDIR");
    };
    var dir_buf: [128]u8 = undefined;
    const dir = try std.fmt.bufPrint(dir_buf[0 .. dir_buf.len - 1], "/tmp/velocitty-kitty-dir-{d}", .{std.os.linux.getpid()});
    dir_buf[dir.len] = 0;
    const dir_z = dir_buf[0..dir.len :0];
    try std.testing.expectEqual(std.os.linux.E.SUCCESS, std.os.linux.errno(std.os.linux.mkdir(dir_z.ptr, 0o700)));
    defer _ = std.os.linux.rmdir(dir_z.ptr);
    try std.testing.expectEqual(@as(c_int, 0), setenv("TMPDIR", dir_z.ptr, 1));
    const path = try std.fmt.allocPrint(allocator, "{s}/tty-graphics-protocol-test", .{dir});
    defer allocator.free(path);
    var path_buf: [256]u8 = undefined;
    const path_z = toZ(path, &path_buf) orelse unreachable;
    const rc = std.os.linux.open(path_z.ptr, .{ .ACCMODE = .WRONLY, .CREAT = true, .EXCL = true }, 0o600);
    try std.testing.expectEqual(std.os.linux.E.SUCCESS, std.os.linux.errno(rc));
    defer _ = std.os.linux.unlink(path_z.ptr);
    const fd: i32 = @intCast(rc);
    try std.testing.expectEqual(@as(usize, 4), std.os.linux.write(fd, "data", 4));
    _ = std.os.linux.close(fd);
    const encoded = try allocator.alloc(u8, std.base64.standard.Encoder.calcSize(path.len));
    defer allocator.free(encoded);
    _ = std.base64.standard.Encoder.encode(encoded, path);
    const data = try loadPayload(allocator, .{ .transmission = 't', .payload = encoded });
    defer allocator.free(data);
    try std.testing.expectEqualStrings("data", data);
    try std.testing.expect(openRegular(path, false) == null);
    try std.testing.expect(tempInDir("/some/tty-graphics-protocol-x", "relative") == null);
    try std.testing.expect(tempInDir("/some/tty-graphics-protocol-x", "/some/../some") == null);
    try std.testing.expect(openRegular("/dev/null", false) == null);
}

test "placements are anchored to absolute lines and expire with history" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    // Screen row 1 when 100 lines were already in history: line 101..102.
    try std.testing.expect(store.placeImage(.{ .id = 0, .width = 1, .height = 2, .rgba = try gpa.alloc(u8, 8) }, .{ .row = 1, .base = 100 }, 0));
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=900,r=1,q=2;/wAA/w==\x1b\\", .{ .row = 3, .base = 100 }, 4, 4, 0, .{});
    try std.testing.expectEqual(@as(i64, 101), store.placements.items[0].row);
    try std.testing.expectEqual(@as(i64, 103), store.min_end[0]);
    store.expire(0, 102);
    try std.testing.expectEqual(@as(usize, 2), store.images.items.len);
    store.expire(0, 103);
    try std.testing.expectEqual(@as(usize, 1), store.images.items.len);
    try std.testing.expectEqual(@as(u32, 900), store.images.items[0].id);
    try std.testing.expectEqual(@as(i64, 104), store.min_end[0]);
    store.expire(0, 104);
    try std.testing.expectEqual(@as(usize, 0), store.placements.items.len);
    try std.testing.expect(store.find(900) != null);
    _ = store.feed("\x1b_Ga=d,d=I,i=900,q=2\x1b\\", .{}, 4, 4, 0, .{});
    try std.testing.expectEqual(@as(usize, 0), store.images.items.len);
}

test "region scroll moves only placements inside the region" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    try std.testing.expect(store.placeImage(.{ .id = 0, .width = 1, .height = 1, .rgba = try gpa.alloc(u8, 4) }, .{ .row = 0 }, 1));
    try std.testing.expect(store.placeImage(.{ .id = 0, .width = 1, .height = 2, .rgba = try gpa.alloc(u8, 8) }, .{ .row = 3 }, 1));
    store.scrollRegion(1, 0, 2, 5, 1);
    try std.testing.expectEqual(@as(i64, 0), store.placements.items[0].row);
    try std.testing.expectEqual(@as(i64, 2), store.placements.items[1].row);
    store.scrollRegion(1, 0, 2, 5, 2);
    try std.testing.expectEqual(@as(usize, 1), store.placements.items.len);
    try std.testing.expectEqual(@as(i64, 0), store.placements.items[0].row);
}

test "images decode when first drawn, not when transmitted" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=T,f=100,i=1,q=2;" ++ png_1x1_b64 ++ "\x1b\\", .{ .row = 1 }, 8, 4, 0, .{});
    _ = store.feed("\x1b_Ga=t,f=100,i=2,q=2;" ++ png_1x1_b64 ++ "\x1b\\", .{}, 8, 4, 0, .{});
    const shown = store.find(1).?;
    // Size comes from the IHDR; pixels wait for a frame.
    try std.testing.expectEqual(@as(u32, 1), shown.width);
    try std.testing.expect(shown.pending != null and shown.rgba.len == 0);
    // Placed below the view: still not decoded.
    store.decodeVisible(0, -10, 4);
    try std.testing.expect(store.find(1).?.pending != null);
    store.decodeVisible(0, 0, 4);
    try std.testing.expect(store.find(1).?.pending == null);
    try std.testing.expectEqual(@as(u8, 255), store.find(1).?.rgba[0]);
    // Image 2 has no placement: never decoded, freed with the store.
    try std.testing.expect(store.find(2).?.pending != null);
}

test "screen clear removes placements but retains named image data" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    // On screen (lines 100..103), above it, and an image with an explicit id.
    try std.testing.expect(store.placeImage(.{ .id = 0, .width = 1, .height = 1, .rgba = try gpa.alloc(u8, 4) }, .{ .row = 1, .base = 100 }, 0));
    try std.testing.expect(store.placeImage(.{ .id = 0, .width = 1, .height = 1, .rgba = try gpa.alloc(u8, 4) }, .{ .row = 0, .base = 90 }, 0));
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=7,q=2;/wAA/w==\x1b\\", .{ .row = 2, .base = 100 }, 4, 4, 0, .{});
    try std.testing.expectEqual(@as(usize, 3), store.images.items.len);
    store.dropVisible(0, 100, 4);
    // History stays; anonymous visible data is freed, named data is cached.
    try std.testing.expectEqual(@as(usize, 1), store.placements.items.len);
    try std.testing.expectEqual(@as(i64, 90), store.placements.items[0].row);
    try std.testing.expectEqual(@as(usize, 2), store.images.items.len);
    try std.testing.expect(store.find(7) != null);
}

test "named data can be placed again after expiry deletion and screen drop" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=1,q=2;/wAA/w==\x1b\\", .{ .row = 0 }, 8, 4, 0, .{});
    _ = store.feed("\x1b_Ga=t,f=32,s=1,v=1,i=2,q=2;/wAA/w==\x1b\\", .{}, 8, 4, 0, .{});
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=3,q=2;/wAA/w==\x1b\\", .{ .row = 2 }, 8, 4, 0, .{});
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=4,q=2;/wAA/w==\x1b\\", .{ .row = 3 }, 8, 4, 0, .{});
    // History scroll: image 1 (line 0) expires.
    store.expire(0, 1);
    try std.testing.expect(store.find(1) != null);
    try std.testing.expect(store.find(2) != null);
    // Lowercase deletion removes only placements, not the named data.
    _ = store.feed("\x1b_Ga=d,d=i,i=3\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expect(store.find(3) != null);
    // Image 2 is placed later; a screen drop still retains named data.
    _ = store.feed("\x1b_Ga=p,i=2\x1b\\", .{ .row = 1 }, 8, 4, 0, .{});
    try std.testing.expectEqual(@as(usize, 2), store.placements.items.len);
    store.dropScreen(0);
    try std.testing.expectEqual(@as(usize, 4), store.images.items.len);
    _ = store.feed("\x1b_Ga=p,i=3,C=1,q=2\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expectEqual(@as(usize, 1), store.placements.items.len);
}

test "a placement partly above the region keeps scrolling out" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    // 3 rows tall at line 4; region 2..8.
    try std.testing.expect(store.placeImage(.{ .id = 0, .width = 1, .height = 3, .rgba = try gpa.alloc(u8, 12) }, .{ .row = 4 }, 1));
    store.scrollRegion(1, 0, 2, 8, 3); // row 1, end 4: partly above lo=2
    try std.testing.expectEqual(@as(i64, 1), store.placements.items[0].row);
    store.scrollRegion(1, 0, 2, 8, 1); // row 0, end 3
    try std.testing.expectEqual(@as(usize, 1), store.placements.items.len);
    store.scrollRegion(1, 0, 2, 8, 1); // end 2 <= lo: gone
    try std.testing.expectEqual(@as(usize, 0), store.placements.items.len);
    try std.testing.expectEqual(@as(usize, 0), store.images.items.len);
}

test "failed lazy decode removes the image and its placements" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=1;AAAA\x1b\\", .{ .row = 0 }, 8, 4, 0, .{});
    try std.testing.expect(store.find(1) != null);
    store.decodeVisible(0, 0, 4);
    try std.testing.expect(store.find(1) == null);
    try std.testing.expectEqual(@as(usize, 0), store.placements.items.len);
}

test "retransmitting an id drops the old placements" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=1,q=2;/wAA/w==\x1b\\", .{ .row = 0 }, 8, 4, 0, .{});
    _ = store.feed("\x1b_Ga=t,f=32,s=1,v=1,i=1,q=2;/wAA/w==\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expectEqual(@as(usize, 0), store.placements.items.len);
    try std.testing.expectEqual(@as(usize, 1), store.images.items.len);
}

test "anonymous graphics preserve named images and placements" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,i=1,C=1,q=2;/wAA/w==\x1b\\", .{}, 8, 4, 0, .{});
    try std.testing.expect(store.placeImage(.{ .id = 0, .width = 1, .height = 1, .rgba = try gpa.dupe(u8, &.{ 0, 255, 0, 255 }) }, .{ .row = 1 }, 0));
    _ = store.feed("\x1b_Ga=T,f=32,s=1,v=1,C=1,q=2;AAD//w==\x1b\\", .{ .row = 2 }, 8, 4, 0, .{});
    try std.testing.expectEqual(@as(usize, 3), store.images.items.len);
    try std.testing.expectEqual(@as(usize, 3), store.placements.items.len);
    try std.testing.expect(!store.find(1).?.assigned);
    try std.testing.expect(store.find(2).?.assigned);
    try std.testing.expect(store.find(3).?.assigned);
    store.decodeVisible(0, 0, 4);
    try std.testing.expectEqualSlices(u8, &.{ 255, 0, 0, 255 }, store.find(1).?.rgba);
    try std.testing.expectEqualSlices(u8, &.{ 0, 255, 0, 255 }, store.find(2).?.rgba);
    try std.testing.expectEqualSlices(u8, &.{ 0, 0, 255, 255 }, store.find(3).?.rgba);
}

test "anonymous image ids wrap and skip occupied ids" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    _ = store.feed("\x1b_Ga=t,f=32,s=1,v=1,i=4294967295,q=2;/wAA/w==\x1b\\", .{}, 8, 4, 0, .{});
    _ = store.feed("\x1b_Ga=t,f=32,s=1,v=1,i=1,q=2;/wAA/w==\x1b\\", .{}, 8, 4, 0, .{});
    store.next_id = std.math.maxInt(u32);
    try std.testing.expect(store.placeImage(.{ .id = 0, .width = 1, .height = 1, .rgba = try gpa.dupe(u8, &.{ 0, 255, 0, 255 }) }, .{}, 0));
    try std.testing.expectEqual(@as(usize, 3), store.images.items.len);
    try std.testing.expect(store.find(2).?.assigned);
    try std.testing.expect(!store.find(std.math.maxInt(u32)).?.assigned);
    try std.testing.expect(!store.find(1).?.assigned);
}

test "an encoded image larger than the decoder takes is refused at transmission" {
    const gpa = std.testing.allocator;
    var store = Store.init(gpa);
    defer store.deinit();
    var png: [33]u8 = undefined;
    @memcpy(png[0..16], "\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDR");
    std.mem.writeInt(u32, png[16..20], ImageCodec.max_dimension + 1, .big);
    std.mem.writeInt(u32, png[20..24], 1, .big);
    @memcpy(png[24..33], "\x08\x06\x00\x00\x00\x00\x00\x00\x00");
    var b64: [44]u8 = undefined;
    var seq_buf: [128]u8 = undefined;
    const seq = try std.fmt.bufPrint(&seq_buf, "\x1b_Ga=T,f=100,i=9;{s}\x1b\\", .{std.base64.standard.Encoder.encode(&b64, &png)});
    _ = store.feed(seq, .{}, 8, 8, 0, .{});
    try std.testing.expect(std.mem.indexOf(u8, store.reply[0..store.reply_len], "EINVAL") != null);
    try std.testing.expect(store.find(9) == null);
}
