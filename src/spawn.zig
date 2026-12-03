//! Starting programs on Linux from a process whose other threads may hold
//! allocator locks: everything that could allocate happens before `fork`,
//! and the child makes only system calls until it execs.
const std = @import("std");
const env = @import("env.zig");
const linux = std.os.linux;

/// `name` resolved against $PATH to an executable file, NUL-terminated in `buf`.
pub fn findOnPath(name: []const u8, buf: *[4096]u8) ?[*:0]const u8 {
    if (std.mem.indexOfScalar(u8, name, '/') != null) {
        if (name.len >= buf.len) return null;
        @memcpy(buf[0..name.len], name);
        buf[name.len] = 0;
        return @ptrCast(buf);
    }
    const path = env.get("PATH") orelse return null;
    var it = std.mem.tokenizeScalar(u8, path, ':');
    while (it.next()) |dir| {
        if (dir.len + 1 + name.len >= buf.len) continue;
        @memcpy(buf[0..dir.len], dir);
        buf[dir.len] = '/';
        @memcpy(buf[dir.len + 1 ..][0..name.len], name);
        buf[dir.len + 1 + name.len] = 0;
        const z: [*:0]const u8 = @ptrCast(buf);
        if (std.c.access(z, std.c.X_OK) == 0) return z;
    }
    return null;
}

/// In a forked child: run `file` with stdout on `stdout` (else /dev/null),
/// stdin and stderr on /dev/null, no other inherited descriptors, and
/// environment `envp` (null: this process's).
pub fn exec(file: [*:0]const u8, argv: [*:null]const ?[*:0]const u8, stdout: ?linux.fd_t, envp: ?[*:null]const ?[*:0]const u8) noreturn {
    if (stdout) |fd| _ = linux.dup2(fd, 1);
    const null_fd = linux.open("/dev/null", .{ .ACCMODE = .RDWR }, 0);
    if (linux.errno(null_fd) == .SUCCESS) {
        const fd: i32 = @intCast(null_fd);
        _ = linux.dup2(fd, 0);
        if (stdout == null) _ = linux.dup2(fd, 1);
        _ = linux.dup2(fd, 2);
    }
    if (linux.errno(linux.syscall3(.close_range, 3, std.math.maxInt(u32), 0)) != .SUCCESS) {
        // Pre-5.9 kernels or a filter: close what a terminal plausibly holds.
        var fd: i32 = 3;
        while (fd < 4096) : (fd += 1) _ = linux.close(fd);
    }
    _ = linux.execve(file, argv, envp orelse @ptrCast(std.c.environ));
    linux.exit(127);
}
