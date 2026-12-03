const std = @import("std");
const builtin = @import("builtin");

const Platform = @import("platform/platform.zig");

const CircBuffer = @import("circbuffer.zig").CircBuffer;
const VtState = @import("vt.zig").VtState;
const Draw = @import("draw.zig");
const Present = @import("present.zig");
const TypeCtx = @import("type.zig").Context;
const Scheme = @import("scheme.zig");
const Select = @import("select.zig");
const Link = @import("link.zig");
const Uri = @import("uri.zig");
const Desktop = @import("desktop.zig");
const Identity = @import("identity.zig");
const Diagnostics = @import("diagnostics.zig");
const Host = @import("host.zig");
const Input = @import("input.zig");

const Startup = @import("startup.zig");
const FontSource = @import("fontsource.zig");

const type_options: @import("type.zig").Options = .{};

/// Bind the configured font set to `ctx`.
fn loadFonts(ctx: *TypeCtx, io: std.Io, config: *const Scheme.Config) !void {
    var names: [Scheme.max_font_fallbacks][]const u8 = undefined;
    var request = config.fonts(&names);
    request.cache = true;
    try FontSource.bind(ctx, io, request);
}

fn pointsToPixels(pt: f32, dpi: f32) f32 {
    return @max(1, pt * dpi / 72.0);
}

/// CSS/Wayland px: 1px = 1/96 in, times the compositor scale. X11 mm-DPI is the
/// panel's physical density and does not move when the Wayland scale changes
/// (`xwayland.force_zero_scaling`), so it must not be the font baseline.
fn fontPixels(config: Scheme.Config, scale: f32) f32 {
    return pointsToPixels(config.font_size, 96.0 * scale);
}

fn scalePx(v: u32, scale: f32) u32 {
    if (v == 0) return 0;
    return @max(1, @as(u32, @intFromFloat(@round(@as(f32, @floatFromInt(v)) * scale))));
}

/// How big things are on screen: the display scale and the font, cell and
/// padding sizes it gives.
const Metrics = struct {
    scale: f32,
    size_px: f32,
    cell_w: u32,
    cell_h: u32,
    /// The baseline's offset from a cell's top.
    baseline: f32,
    pad_px: u32,

    /// The cell comes from the font; without one, an 8x16 cell (scaled).
    /// An unusable `scale` sizes things as 1 does.
    fn of(config: *const Scheme.Config, scale: f32, fonts: ?*TypeCtx) Metrics {
        const s = if (Desktop.validScale(scale)) scale else 1;
        const size_px = fontPixels(config.*, s);
        var m: Metrics = .{
            .scale = scale,
            .size_px = size_px,
            .cell_w = scalePx(8, s),
            .cell_h = scalePx(16, s),
            .baseline = Draw.Glyphs.of(fonts, size_px).baseline,
            .pad_px = scalePx(config.pad_px, s),
        };
        if (fonts) |ctx| if (ctx.cellMetrics(size_px)) |c| {
            m.cell_w = c.w;
            m.cell_h = c.h;
        };
        return m;
    }

    fn glyphs(m: Metrics, fonts: ?*TypeCtx) Draw.Glyphs {
        return .{ .fonts = fonts, .size_px = m.size_px, .baseline = m.baseline };
    }
};

/// Fit the grid to the window: resize the terminal (and tell the PTY) and
/// the frame. An error leaves them out of step; the app stops on it.
fn syncGrid(window: anytype, term: *VtState, frame: *Draw.Frame, pty: anytype, m: Metrics) !void {
    const fb = window.framebuffer();
    term.setPixelSize(m.cell_w, m.cell_h, fb.width, fb.height);
    const next = gridDims(fb.width, fb.height, m.cell_w, m.cell_h, m.pad_px);

    if (next.cols != term.cols or next.rows != term.rows) {
        try term.resize(next.cols, next.rows);
        pty.setWinsize(.{
            .cols = term.cols,
            .rows = term.rows,
            .px_w = @intCast(@min(fb.width, std.math.maxInt(u16))),
            .px_h = @intCast(@min(fb.height, std.math.maxInt(u16))),
        });
        frame.invalidate();
    }
    try frame.fit(term);
}

fn flushReply(pty: *Platform.Pty, term: *VtState) void {
    const reply = term.takeReply();
    if (reply.len != 0) pty.write(reply);
}

/// The window's shape for an application's pointer request (each has one
/// of the same name).
fn pointerShape(p: Host.Pointer) Platform.CursorShape {
    return switch (p) {
        inline else => |t| @field(Platform.CursorShape, @tagName(t)),
    };
}

fn zcopy(buf: []u8, src: []const u8) [:0]u8 {
    const n = @min(src.len, buf.len - 1);
    @memcpy(buf[0..n], src[0..n]);
    buf[n] = 0;
    return buf[0..n :0];
}

fn drainHost(window: *Platform.Window, term: *VtState) void {
    const req = term.takeHostRequests();
    if (req.title) |title| {
        var buf: [256]u8 = undefined;
        window.setTitle(zcopy(&buf, title));
    }
    if (req.app_id) |id| {
        var buf: [128]u8 = undefined;
        window.setClass(zcopy(&buf, id));
    }
    if (req.pointer) |p| window.setPointer(pointerShape(p));
    if (req.clipboard) |clip| {
        if (clip.into.clipboard) window.setClipboard(clip.text);
        if (clip.into.primary) window.setPrimary(clip.text);
    }
    if (req.notification) |n| Desktop.notify(n.title, n.body);
}

fn gridDims(px_w: u32, px_h: u32, cell_w: u32, cell_h: u32, pad: u32) struct { cols: u16, rows: u16 } {
    const cw = @max(cell_w, 1);
    const ch = @max(cell_h, 1);
    const inner_w = px_w -| (2 * pad);
    const inner_h = px_h -| (2 * pad);
    return .{
        .cols = @intCast(@max(1, inner_w / cw)),
        .rows = @intCast(@max(1, inner_h / ch)),
    };
}

/// The window's buffer as a present target.
fn target(fb: *const Platform.Framebuffer) Present.Target {
    return .{ .pixels = fb.pixels, .width = fb.width, .height = fb.height, .stride = fb.stride };
}

/// Mouse selection and click bookkeeping.
const Mouse = struct {
    sel: Select.State = .{},
    dragging: bool = false,
    drag_moved: bool = false,
    clicks: u8 = 0,
    click_time: u32 = 0,
    click_col: u16 = 0,
    click_row: u16 = 0,
    /// The button held while an application reports the mouse.
    held: Platform.Event.Button = .none,
    /// The hand pointer is up: Ctrl is held over a link.
    link_hover: bool = false,

    fn reset(self: *Mouse) void {
        // Neither a drag nor a multi-click sequence may span focus changes.
        self.held = .none;
        self.dragging = false;
        self.clicks = 0;
    }

    fn clickKind(self: *Mouse, p: Select.Point, time: u32) Select.Kind {
        const chained = self.clicks != 0 and p.col == self.click_col and p.row == self.click_row and time -% self.click_time < 500;
        self.clicks = if (chained) self.clicks % 3 + 1 else 1;
        self.click_time = time;
        self.click_col = p.col;
        self.click_row = p.row;
        return switch (self.clicks) {
            2 => .word,
            3 => .line,
            else => .cell,
        };
    }
};

/// The terminal window: its parts, its sizes, and what the loop must do next.
const App = struct {
    allocator: std.mem.Allocator,
    io: std.Io,
    config: Scheme.Config,
    window: *Platform.Window,
    pty: *Platform.Pty,
    term: *VtState,
    frame: *Draw.Frame,
    fonts: *TypeCtx,
    /// `fonts` holds a usable font set.
    has_fonts: bool,
    metrics: Metrics,
    /// The display as the desktop reports it: on Linux the compositor's
    /// scale and refresh rate; elsewhere only the startup scale (the
    /// toolkit environment's), as the window reports the rest.
    display: Desktop.Display,
    /// Frames per second: the display's refresh rate.
    hz: u32,
    running: bool = true,
    need_draw: bool = true,
    need_layout: bool = true,
    presenter: Present.Presenter = .{},
    mouse: Mouse = .{},

    fn typeCtx(self: *App) ?*TypeCtx {
        return if (self.has_fonts) self.fonts else null;
    }

    /// Re-read the display: updates `hz` and returns the scale. Linux asks
    /// the compositor, a socket round-trip, only at layout (at most every
    /// half second) and reload (always); macOS and Windows read the window
    /// every time, the 250 ms poll included.
    fn readDisplay(self: *App, why: enum { poll, layout, reload }) f32 {
        if (builtin.os.tag == .linux) {
            if (why != .poll) self.display.refresh(self.io, why == .reload);
            self.hz = self.display.hz;
            return self.display.scale;
        }
        const rate = self.window.refreshRate();
        if (rate != 0) self.hz = rate;
        return self.window.scale();
    }

    /// Fit the grid to the window and the display scale, when asked to.
    fn layout(self: *App) !void {
        if (!self.need_layout) return;
        const next_scale = self.readDisplay(.layout);
        var changed = false;
        if (@abs(next_scale - self.metrics.scale) > 0.01) {
            self.metrics = .of(&self.config, next_scale, self.typeCtx());
            self.frame.invalidate();
            changed = true;
        }
        const old_cols = self.term.cols;
        const old_rows = self.term.rows;
        const old_fw = self.frame.width;
        const old_fh = self.frame.height;
        try syncGrid(self.window, self.term, self.frame, self.pty, self.metrics);
        self.need_layout = false;
        if (changed or self.term.cols != old_cols or self.term.rows != old_rows or self.frame.width != old_fw or self.frame.height != old_fh) {
            self.need_draw = true;
        }
    }

    /// Reload the config and theme, then the fonts.
    fn reload(self: *App) !void {
        self.config = Scheme.load(self.io, self.allocator);
        self.term.applyScheme(self.config.scheme);
        try self.rebindFonts();
    }

    /// Bind the configured fonts again (new fonts replace the old ones only
    /// once they load), then lay out again.
    fn rebindFonts(self: *App) !void {
        var next = try TypeCtx.init(self.allocator, type_options);
        if (loadFonts(&next, self.io, &self.config)) |_| {
            self.fonts.deinit();
            self.fonts.* = next;
            self.has_fonts = true;
        } else |_| {
            next.deinit();
            Diagnostics.report("no usable font for \"{s}\" after reload", .{self.config.family() orelse FontSource.default_family});
        }
        self.term.feedText(Diagnostics.take());
        self.metrics = .of(&self.config, self.readDisplay(.reload), self.typeCtx());
        try syncGrid(self.window, self.term, self.frame, self.pty, self.metrics);
        self.frame.invalidate();
        self.need_draw = true;
        self.need_layout = false;
    }

    fn pump(ptr: *anyopaque) void {
        const self: *App = @ptrCast(@alignCast(ptr));
        self.drain();
        self.pty.flush();
    }

    fn drain(self: *App) void {
        var ev: Platform.Event = undefined;
        while (self.window.pollEvent(&ev)) {
            self.dispatch(ev);
        }
    }

    fn dispatch(self: *App, ev: Platform.Event) void {
        switch (ev) {
            .quit => self.running = false,
            .resize => {
                self.clearSel();
                self.need_layout = true;
                self.need_draw = true;
                self.presenter.force = true;
            },

            .redraw => {
                self.need_draw = true;
                self.presenter.force = true;
            },
            .focus_gained => {
                self.mouse.reset();
                self.need_layout = true;
                if (self.term.flags.focus_event) self.pty.write("\x1b[I");
                self.term.setVisible(true);
                flushReply(self.pty, self.term);
            },

            .focus_lost => {
                self.mouse.reset();
                if (self.term.flags.focus_event) self.pty.write("\x1b[O");
                self.term.setVisible(false);
                flushReply(self.pty, self.term);
            },

            .key_press => |k| {
                Startup.mark(.key);
                self.followOutput();
                self.clearSel();
                var buf: [64]u8 = undefined;
                const bytes = Input.key(k.key, k.mods, .of(self.term), k.cp, &buf);
                if (bytes.len != 0) self.pty.write(bytes);
            },
            .mouse_down => |m| self.onMouseDown(m),
            .mouse_up => |m| self.onMouseUp(m),
            .mouse_move => |m| self.onMouseMove(m),
            .copy_request => self.copyClipboard(),
            .mouse_wheel => |w| {
                const ticks: u8 = @max(1, w.steps);
                var t: u8 = 0;
                if (self.term.mouse != .off) {
                    while (t < ticks) : (t += 1) {
                        self.reportMouse(.{ .button = if (w.up) .wheel_up else .wheel_down, .press = true, .motion = false, .x = w.x, .y = w.y, .mods = w.mods });
                    }
                } else if (self.term.altScreen()) {
                    var buf: [64]u8 = undefined;
                    const bytes = Input.key(if (w.up) .arrow_up else .arrow_down, w.mods, .of(self.term), 0, &buf);
                    while (t < ticks) : (t += 1) {
                        if (bytes.len != 0) self.pty.write(bytes);
                    }
                } else {
                    const delta: i32 = if (w.up) @as(i32, ticks) else -@as(i32, ticks);
                    self.term.viewScroll(delta);
                    self.need_draw = true;
                }
            },
            .paste_request => |src| self.window.requestPasteFrom(src),
            .paste => |text| {
                self.followOutput();
                Input.paste(self.pty, .of(self.term), self.allocator, text);
            },
            .text_input => |text| {
                Startup.mark(.key);
                const typed = std.mem.sliceTo(&text, 0);
                if (typed.len != 0) {
                    self.followOutput();
                    self.clearSel();
                    Input.text(self.pty, typed, .of(self.term));
                }
            },
        }
    }

    fn inside(self: *const App, x: i32, y: i32) bool {
        const fb = self.window.framebuffer();
        return x >= 0 and y >= 0 and x < @as(i32, @intCast(fb.width)) and y < @as(i32, @intCast(fb.height));
    }

    fn hit(self: *const App, x: i32, y: i32) Select.Point {
        const o = target(self.window.framebuffer()).origin(self.frame);
        return .{
            .col = clampCell(x - @as(i32, @intCast(o.x)), self.metrics.cell_w, self.term.cols),
            .row = clampCell(y - @as(i32, @intCast(o.y)), self.metrics.cell_h, self.term.rows),
        };
    }

    fn reportMouse(self: *App, r: Input.MouseReport) void {
        const o = target(self.window.framebuffer()).origin(self.frame);
        var buf: [64]u8 = undefined;
        const bytes = Input.mouse(.of(self.term), r, o.x, o.y, self.metrics.cell_w, self.metrics.cell_h, &buf);
        if (bytes.len != 0) self.pty.write(bytes);
    }

    fn reporting(self: *const App, mods: Platform.Event.KeyMod) bool {
        return self.term.mouse != .off and !mods.shift;
    }

    fn onMouseDown(self: *App, m: Platform.Event.Mouse) void {
        if (!self.inside(m.x, m.y)) return;
        if (self.reporting(m.mods)) {
            if (m.button != .none) {
                self.mouse.held = m.button;
                self.reportMouse(.{ .button = .of(m.button), .press = true, .motion = false, .x = m.x, .y = m.y, .mods = m.mods });
            }
            return;
        }
        if (m.button == .middle) {
            self.window.requestPasteFrom(.primary);
            return;
        }
        if (m.button != .left) return;
        const p = self.hit(m.x, m.y);
        if (m.mods.ctrl) {
            var buf: [Uri.max_len]u8 = undefined;
            if (self.linkTarget(p, &buf)) |uri| {
                Desktop.openLink(uri);
                return;
            }
        }
        const kind = self.mouse.clickKind(p, m.time);
        if (m.mods.shift and self.mouse.sel.on) {
            self.mouse.sel.drag(self.term, p.col, p.row);
        } else {
            self.mouse.sel.grab(self.term, p.col, p.row, kind);
        }
        self.mouse.dragging = true;
        self.mouse.drag_moved = kind != .cell;
        self.need_draw = true;
    }

    fn onMouseMove(self: *App, m: Platform.Event.Mouse) void {
        if (!self.mouse.dragging and !self.inside(m.x, m.y)) {
            self.setLinkHover(false);
            return;
        }
        // Over a link while a click would open it: Ctrl held, no reporting
        // app owns the click (or Shift overrides it) and no drag under way.
        var buf: [Uri.max_len]u8 = undefined;
        self.setLinkHover(m.mods.ctrl and !self.mouse.dragging and !self.reporting(m.mods) and
            self.linkTarget(self.hit(m.x, m.y), &buf) != null);
        if (self.term.mouse == .any or (self.term.mouse == .drag and self.mouse.held != .none)) {
            if (!m.mods.shift) {
                self.reportMouse(.{ .button = .of(self.mouse.held), .press = true, .motion = true, .x = m.x, .y = m.y, .mods = m.mods });
                return;
            }
        }
        if (!self.mouse.dragging) return;
        const p = self.hit(m.x, m.y);
        if (p.col != self.mouse.click_col or p.row != self.mouse.click_row) self.mouse.drag_moved = true;
        const prev = self.mouse.sel;
        self.mouse.sel.drag(self.term, p.col, p.row);
        if (std.meta.eql(prev.a, self.mouse.sel.a) and std.meta.eql(prev.b, self.mouse.sel.b)) return;
        self.need_draw = true;
    }

    fn onMouseUp(self: *App, m: Platform.Event.Mouse) void {
        if (self.reporting(m.mods) and m.button != .none) {
            self.reportMouse(.{ .button = .of(m.button), .press = false, .motion = false, .x = m.x, .y = m.y, .mods = m.mods });
            if (self.mouse.held == m.button) self.mouse.held = .none;
            return;
        }
        if (m.button != .left or !self.mouse.dragging) return;
        self.mouse.dragging = false;
        const p = self.hit(m.x, m.y);
        self.mouse.sel.drag(self.term, p.col, p.row);
        if (!self.mouse.drag_moved and self.mouse.sel.kind == .cell) {
            self.clearSel();
            return;
        }
        self.commitPrimary();
        self.need_draw = true;
    }

    /// What a Ctrl-click on the cell opens: its OSC 8 target, else the URL
    /// detected in the text there, when the desktop would take it.
    fn linkTarget(self: *const App, p: Select.Point, buf: []u8) ?[]const u8 {
        const found = Link.targetAt(self.term, p.col, p.row, buf) orelse return null;
        return if (Desktop.canOpen(found)) found else null;
    }

    fn setLinkHover(self: *App, on: bool) void {
        if (on == self.mouse.link_hover) return;
        self.mouse.link_hover = on;
        // Off restores whatever the application last asked for (OSC 22).
        self.window.setPointer(if (on) .hand else pointerShape(self.term.pointer()));
    }

    fn followOutput(self: *App) void {
        if (self.term.scrollOffset() == 0) return;
        self.term.viewBottom();
        self.need_draw = true;
    }

    fn clearSel(self: *App) void {
        if (!self.mouse.sel.on and !self.mouse.dragging) return;
        self.mouse.sel.clear();
        self.mouse.dragging = false;
        self.need_draw = true;
    }

    fn commitPrimary(self: *App) void {
        const text = Select.copyAlloc(self.allocator, self.term, self.mouse.sel) catch return;
        defer self.allocator.free(text);
        if (text.len == 0) return;
        self.window.setPrimary(text);
    }

    fn copyClipboard(self: *App) void {
        if (!self.mouse.sel.on) return;
        const text = Select.copyAlloc(self.allocator, self.term, self.mouse.sel) catch return;
        defer self.allocator.free(text);
        if (text.len == 0) return;
        self.window.setClipboard(text);
    }
};

fn clampCell(px: i32, cell: u32, max_cells: u16) u16 {
    if (max_cells == 0) return 0;
    if (px < 0) return 0;
    const c = @as(u32, @intCast(px)) / @max(cell, 1);
    return @intCast(@min(c, @as(u32, max_cells - 1)));
}

const Cli = struct {
    title: [:0]const u8 = "Velocitty",
    class: [:0]const u8 = "velocitty",
    cwd: ?[:0]const u8 = null,
    cmd: []const [*:0]const u8 = &.{},
};

fn takePrefixed(arg: [:0]const u8, prefix: []const u8) ?[:0]const u8 {
    if (!std.mem.startsWith(u8, arg, prefix)) return null;
    return arg[prefix.len..];
}

fn parseCli(argv: []const [*:0]const u8) Cli {
    var cli: Cli = .{};
    var i: usize = 1;
    while (i < argv.len) : (i += 1) {
        const a = std.mem.span(argv[i]);
        if (std.mem.eql(u8, a, "-e") or std.mem.eql(u8, a, "--")) {
            cli.cmd = argv[i + 1 ..];
            break;
        } else if (takePrefixed(a, "--class=")) |v| {
            cli.class = v;
        } else if (std.mem.eql(u8, a, "--class") and i + 1 < argv.len) {
            i += 1;
            cli.class = std.mem.span(argv[i]);
        } else if (takePrefixed(a, "--title=")) |v| {
            cli.title = v;
        } else if (std.mem.eql(u8, a, "--title") and i + 1 < argv.len) {
            i += 1;
            cli.title = std.mem.span(argv[i]);
        } else if (takePrefixed(a, "--working-directory=")) |v| {
            cli.cwd = v;
        } else if (std.mem.eql(u8, a, "--working-directory") and i + 1 < argv.len) {
            i += 1;
            cli.cwd = std.mem.span(argv[i]);
        }
    }
    return cli;
}

pub fn main(init: std.process.Init.Minimal) !void {
    Startup.init();
    Startup.mark(.main);
    // Debug builds check for leaks; release builds use libc malloc, which
    // reuses freed large blocks (image transfers) instead of mapping and
    // faulting in fresh pages for each one.
    var gpa = std.heap.DebugAllocator(.{}){};
    defer if (builtin.mode == .debug) {
        _ = gpa.deinit();
    };
    const allocator = if (builtin.mode == .debug) gpa.allocator() else std.heap.c_allocator;
    var args_arena = std.heap.ArenaAllocator.init(allocator);
    defer args_arena.deinit();
    const args = try init.args.toSlice(args_arena.allocator());
    const argv = try args_arena.allocator().alloc([*:0]const u8, args.len);
    for (args, 0..) |arg, i| argv[i] = arg.ptr;
    const cli = parseCli(argv);

    var threaded = std.Io.Threaded.init(allocator, .{ .environ = init.environ });
    defer threaded.deinit();
    const io = threaded.io();

    Desktop.installReloadSignal();

    var config = Scheme.load(io, allocator);
    Startup.mark(.config);
    const display = Desktop.Display.init(io);
    Startup.mark(.monitor);

    var fonts: TypeCtx = try TypeCtx.init(allocator, type_options);
    defer fonts.deinit();
    const has_fonts = if (loadFonts(&fonts, io, &config)) |_| true else |_| blk: {
        Diagnostics.report("no usable font for \"{s}\"; drawing without glyphs", .{config.family() orelse FontSource.default_family});
        break :blk false;
    };
    const metrics: Metrics = .of(&config, display.scale, if (has_fonts) &fonts else null);
    Startup.mark(.fonts);

    var cols: u16 = 80;
    var rows: u16 = 24;
    var px_w = @as(u32, cols) * metrics.cell_w + 2 * metrics.pad_px;
    var px_h = @as(u32, rows) * metrics.cell_h + 2 * metrics.pad_px;
    var window = try Platform.Window.open(allocator, cli.title, cli.class, px_w, px_h);
    defer window.close();
    Startup.mark(.window);
    if (builtin.os.tag == .linux) {
        px_w = window.framebuffer().width;
        px_h = window.framebuffer().height;
        const fit = gridDims(px_w, px_h, metrics.cell_w, metrics.cell_h, metrics.pad_px);
        cols = fit.cols;
        rows = fit.rows;
    }

    var pty: Platform.Pty = try Platform.Pty.open(.{
        .cols = cols,
        .rows = rows,
        .px_h = @intCast(@min(px_h, std.math.maxInt(u16))),
        .px_w = @intCast(@min(px_w, std.math.maxInt(u16))),
    }, .{ .argv = cli.cmd, .cwd = if (cli.cwd) |d| d.ptr else null, .term = Identity.term, .program = Identity.program });
    defer pty.close();
    Startup.mark(.pty);

    var ring: CircBuffer = try CircBuffer.create(allocator, CircBuffer.default_capacity);
    defer ring.destroy();

    var term: VtState = try VtState.init(allocator, cols, rows, VtState.default_scrollback);
    defer term.deinit();
    // Image decodes run on worker threads; a frame never waits for one.
    term.decodeImagesInBackground();
    term.applyScheme(config.scheme);
    term.setPixelSize(metrics.cell_w, metrics.cell_h, px_w, px_h);

    var frame = try Draw.Frame.of(allocator, &term);
    defer frame.deinit();
    Startup.mark(.state);

    var app: App = .{
        .allocator = allocator,
        .io = io,
        .config = config,
        .window = &window,
        .pty = &pty,
        .term = &term,
        .frame = &frame,
        .fonts = &fonts,
        .has_fonts = has_fonts,
        .metrics = metrics,
        .display = display,
        .hz = display.hz,
    };
    config = undefined;
    // Config and font errors from startup, shown in-window when stderr is not visible.
    term.feedText(Diagnostics.take());

    const x_fd = window.eventFd();
    var theme_stamp = Scheme.watchStamp(io);
    var last_alpha: u8 = 255;
    var last_ime: [4]i32 = .{ -1, -1, -1, -1 };
    var last_watch_ns: i128 = 0;
    // The config or theme changed on disk: reload it and the fonts.
    var reload = false;
    // Fontconfig's answers changed: bind the fonts again.
    var rebind = false;
    var sync_hold: u32 = 0;

    while (app.running) {
        Desktop.reapNotifications();
        app.drain();
        if (!app.running) break;

        const now_ns: i128 = @intCast(std.Io.Timestamp.now(io, .awake).nanoseconds);
        if (now_ns -| last_watch_ns >= 250_000_000) {
            last_watch_ns = now_ns;
            _ = app.readDisplay(.poll);
            if (Scheme.watchStamp(io) != theme_stamp) reload = true;
        }

        if (Desktop.takeReloadSignal() or reload) {
            reload = false;
            rebind = false;
            try app.reload();
            theme_stamp = Scheme.watchStamp(io);
        } else if (rebind) {
            rebind = false;
            try app.rebindFonts();
        }

        try app.layout();

        var hangup = false;
        const source = Platform.PtySource{ .pty = &pty, .window = &window };
        const pump: CircBuffer.Pump = .{
            .ctx = @ptrCast(&app),
            .tick = App.pump,
            // macOS has no event descriptor (-1) to flood.
            .floods = builtin.os.tag != .macos or x_fd >= 0,
        };
        ring.readSource(source, .{
            .hz = app.hz,
            .pump = pump,
            .interactive = builtin.os.tag == .macos and !term.flags.sync_output,
        }, term.sink()) catch {
            hangup = true;
        };
        // readSource returns at least once per frame period, so finished
        // decodes appear within a frame even when the PTY is idle.
        if (term.collectImages()) app.need_draw = true;
        // The pump may have handled a resize during the read.
        try app.layout();

        ring.drain(term.sink(), .frame);
        if (ring.fed) {
            ring.fed = false;
            app.need_draw = true;
        }
        drainHost(&window, &term);
        if (term.scheme.bg.a != last_alpha) {
            last_alpha = term.scheme.bg.a;
            window.setOpacity(last_alpha);
        }
        flushReply(&pty, &term);
        pty.flush();

        const idle = !app.need_draw;
        const hold_sync = term.flags.sync_output and sync_hold < app.hz;
        if (app.need_draw and !hold_sync) {
            const m = app.metrics;
            frame.draw(&term, m.glyphs(app.typeCtx()), app.mouse.sel);
            switch (app.presenter.update(target(window.framebuffer()), &frame, Draw.padColor(&term))) {
                .none => {},
                .all => window.present(),
                .rows => |r| window.presentRect(r.y, r.h),
            }
            Startup.mark(.frame);
            app.need_draw = false;
            sync_hold = 0;
            // IME candidate window follows the cursor cell (buffer pixels).
            const o = target(window.framebuffer()).origin(&frame);
            const cur = term.cursorCell();
            const ime: [4]i32 = .{
                @intCast(o.x + @as(u32, cur.col) * m.cell_w),
                @intCast(o.y + @as(u32, cur.row) * m.cell_h),
                @intCast(m.cell_w),
                @intCast(m.cell_h),
            };
            if (!std.mem.eql(i32, &ime, &last_ime)) {
                last_ime = ime;
                window.setTextInputRect(ime[0], ime[1], ime[2], ime[3]);
            }
        } else if (app.need_draw and hold_sync) {
            sync_hold += 1;
        }

        if (FontSource.tick(io, idle)) rebind = true;
        if (hangup) app.running = false;
    }
}

test "multi-click sequences stop at focus changes" {
    var a: Mouse = .{};
    var b: Mouse = .{};
    const p: Select.Point = .{ .col = 4, .row = 2 };
    try std.testing.expectEqual(Select.Kind.cell, a.clickKind(p, 100));
    try std.testing.expectEqual(Select.Kind.word, a.clickKind(p, 150));
    a.dragging = true;
    a.held = .left;
    a.reset(); // focus leaves A for B
    try std.testing.expect(!a.dragging);
    try std.testing.expectEqual(Platform.Event.Button.none, a.held);
    try std.testing.expectEqual(Select.Kind.cell, b.clickKind(p, 200));
    b.reset();
    a.reset(); // focus returns to A inside the double-click timeout
    try std.testing.expectEqual(Select.Kind.cell, a.clickKind(p, 250));
    try std.testing.expectEqual(Select.Kind.word, a.clickKind(p, 300));
    try std.testing.expectEqual(Select.Kind.line, a.clickKind(p, 350));
    try std.testing.expectEqual(Select.Kind.cell, a.clickKind(p, 400));
    try std.testing.expectEqual(Select.Kind.cell, a.clickKind(p, 900));
}

test "resize allocation errors propagate without publishing new grid dimensions" {
    var failing = std.testing.FailingAllocator.init(std.testing.allocator, .{});
    var term = try VtState.init(failing.allocator(), 8, 2, 8);
    defer term.deinit();
    var frame = try Draw.Frame.init(std.testing.allocator, 64, 32);
    defer frame.deinit();
    var window: struct {
        fb: Platform.Framebuffer = .{ .pixels = &.{}, .width = 128, .height = 64, .stride = 128 },
        fn framebuffer(self: *@This()) *Platform.Framebuffer {
            return &self.fb;
        }
    } = .{};
    var pty: struct {
        fn setWinsize(_: *@This(), _: Platform.Dimensions) void {
            @panic("failed resize must not update the PTY");
        }
    } = .{};
    failing.fail_index = failing.alloc_index;
    const metrics: Metrics = .{ .scale = 1, .size_px = 16, .cell_w = 8, .cell_h = 16, .baseline = 13, .pad_px = 0 };
    try std.testing.expectError(error.OutOfMemory, syncGrid(&window, &term, &frame, &pty, metrics));
    try std.testing.expectEqual(@as(u16, 8), term.cols);
    try std.testing.expectEqual(@as(u16, 2), term.rows);
}
