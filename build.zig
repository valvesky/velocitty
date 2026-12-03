const std = @import("std");

const targets: []const std.Target.Query = &.{
    .{ .cpu_arch = .aarch64, .os_tag = .macos },
    .{ .cpu_arch = .x86_64, .os_tag = .macos },
    .{ .cpu_arch = .aarch64, .os_tag = .linux, .abi = .gnu, .glibc_version = .{ .major = 2, .minor = 28, .patch = 0 } },
    .{ .cpu_arch = .aarch64, .os_tag = .linux, .abi = .musl },
    .{ .cpu_arch = .x86_64, .os_tag = .linux, .abi = .gnu, .glibc_version = .{ .major = 2, .minor = 28, .patch = 0 } },
    .{ .cpu_arch = .x86_64, .os_tag = .linux, .abi = .musl },
    .{ .cpu_arch = .x86_64, .os_tag = .windows, .abi = .gnu },
};

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const macos_sdk = b.option([]const u8, "macos-sdk", "macOS SDK directory for cross-compilation");
    const release_os = b.option(std.Target.Os.Tag, "release-os", "Restrict release/package builds to one operating system");

    // Main build step (optimize from -Doptimize / --release; default Debug).
    const exe = buildExeForTarget(b, target, optimize, macos_sdk);
    b.installArtifact(exe);
    if (target.result.os.tag == .linux) {
        b.installFile("assets/velocitty.desktop", "share/applications/velocitty.desktop");
        b.installFile("assets/icon.png", "share/icons/hicolor/512x512/apps/velocitty.png");
        b.installFile("velocitty.1", "share/man/man1/velocitty.1");
    }
    const check_step = b.step("check", "Compile the app and tests without running them");
    check_step.dependOn(&exe.step);
    const tests = TestSteps{
        .run = b.step("test", "Run every Zig and Peak regression"),
        .check = check_step,
        .install = b.step("test-install", "Install the test executables to zig-out/tests"),
    };
    const zig_tests = b.addTest(.{ .name = "velocitty-test", .root_module = appModule(b, target, optimize, "src/tests.zig", macos_sdk) });
    if (target.result.os.tag == .windows) zig_tests.win32_manifest = b.path("assets/velocitty.manifest");
    tests.add(b, zig_tests);
    // Peak regressions in C: each compiles Peak itself, as `#include "peak.c"`.
    const c_tests: []const []const u8 = if (target.result.os.tag == .linux)
        &.{ "tests/peak_native.c", "tests/peak_x11.c", "tests/peak_pointer.c", "tests/peak_present.c", "tests/peak_no_gamepad.c" }
    else
        &.{"tests/peak_native.c"};
    for (c_tests) |source| {
        const mod = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true });
        addPeakSource(mod, b, target, source);
        addMacSdk(mod, b, target, macos_sdk);
        const c_test = b.addExecutable(.{ .name = std.fs.path.stem(source), .root_module = mod });
        if (target.result.os.tag == .windows) c_test.win32_manifest = b.path("assets/velocitty.manifest");
        tests.add(b, c_test);
    }
    // Zig tests of the platform wrapper over Peak internals driven from C.
    if (target.result.os.tag == .linux) {
        for ([_][]const u8{ "peak_keyboard", "pty_queue" }) |name| {
            const platform = b.createModule(.{ .root_source_file = b.path("src/platform/platform.zig"), .target = target, .optimize = optimize, .link_libc = true });
            const mod = b.createModule(.{ .root_source_file = b.path(b.fmt("tests/{s}.zig", .{name})), .target = target, .optimize = optimize, .link_libc = true });
            mod.addImport("platform", platform);
            addPeakSource(mod, b, target, b.fmt("tests/{s}.c", .{name}));
            tests.add(b, b.addTest(.{ .name = name, .root_module = mod }));
        }
    }

    const run_cmd = b.addRunArtifact(exe);
    run_cmd.step.dependOn(b.getInstallStep());
    run_cmd.addPassthruArgs();

    const run_step = b.step("run", "Run velocitty");
    run_step.dependOn(&run_cmd.step);

    const bench_mod = b.createModule(.{
        .root_source_file = b.path(if (b.option(bool, "bench-profile", "Instrument isSpanObsolete in the benchmark") orelse false) "src/bench-profile.zig" else "src/bench.zig"),
        .target = target,
        .optimize = b.option(std.builtin.OptimizeMode, "bench-optimize", "Bench optimize mode (default ReleaseFast)") orelse .ReleaseFast,
        .link_libc = true,
    });
    addStbTrueType(bench_mod, b);
    const bench_exe = b.addExecutable(.{
        .name = "velocitty-bench",
        .root_module = bench_mod,
    });
    if (target.result.os.tag == .linux) check_step.dependOn(&bench_exe.step);
    const bench_run = b.addRunArtifact(bench_exe);
    bench_run.setCwd(b.path("."));
    bench_run.has_side_effects = true;
    bench_run.addPassthruArgs();
    const bench_step = b.step("bench", "Run PTY pipeline, glyph cache and render benchmarks (ReleaseFast)");
    bench_step.dependOn(&bench_run.step);
    const bench_install = b.step("bench-install", "Install velocitty-bench to zig-out/bin (for +terminal-stream and scripts)");
    bench_install.dependOn(&b.addInstallArtifact(bench_exe, .{}).step);

    // Each OS uses its native SDK; Linux hosts can also build Windows directly.
    const release_step = b.step("release", "Build ReleaseFast binaries for available target SDKs");
    const package_step = b.step("package", "Build native tar.gz, Windows ZIP/installer, and macOS DMG packages");
    package_step.dependOn(release_step);

    const version = @import("build.zig.zon").version;

    for (targets) |query| {
        const resolved = b.resolveTargetQuery(query);
        if (release_os) |os| if (resolved.result.os.tag != os) continue;
        if (!canLinkReleaseTarget(resolved, macos_sdk)) continue;
        // Keep ABI version requirements in the binary, not in artifact names.
        var package_query = query;
        package_query.glibc_version = null;
        const triple = package_query.zigTriple(b.allocator) catch @panic("OOM");

        const exe_rel = buildExeForTarget(b, resolved, .ReleaseFast, macos_sdk);

        const install = b.addInstallArtifact(exe_rel, .{
            .dest_dir = .{ .override = .{ .custom = triple } },
        });

        release_step.dependOn(&install.step);

        const pkg_cmd = b.addSystemCommand(&.{if (@import("builtin").os.tag == .windows) "python" else "python3"});
        pkg_cmd.addFileArg(b.path("scripts/package.py"));
        pkg_cmd.addArg(version);
        pkg_cmd.addArg(triple);
        pkg_cmd.addArtifactArg(exe_rel);

        // Relative to the build root (cwd below).
        pkg_cmd.addArg("packages");
        if (resolved.result.os.tag == .windows and @import("builtin").os.tag != .windows) pkg_cmd.addArg("--portable-only");
        pkg_cmd.setCwd(b.path("."));
        pkg_cmd.stdio = .inherit;
        pkg_cmd.has_side_effects = true;
        pkg_cmd.disable_zig_progress = true;
        pkg_cmd.setName(b.fmt("package-{s}", .{triple}));
        package_step.dependOn(&pkg_cmd.step);
    }

    // `install` is Zig's prefix step (zig-out by default). This one is the
    // host ReleaseFast copy to /usr so it shows up on PATH and the Omarchy menu.
    // Privilege: sudo when stdin is a TTY, pkexec (polkit dialog) otherwise.
    const host_target = b.resolveTargetQuery(.{});
    const usr_exe = buildExeForTarget(b, host_target, .ReleaseFast, macos_sdk);
    const usr_cmd = b.addSystemCommand(&.{"bash"});
    usr_cmd.addFileArg(b.path("scripts/install-usr.sh"));
    usr_cmd.addArtifactArg(usr_exe);
    usr_cmd.addFileArg(b.path("assets/velocitty.desktop"));
    usr_cmd.addFileArg(b.path("assets/icon.png"));
    usr_cmd.addFileArg(b.path("velocitty.1"));
    usr_cmd.stdio = .inherit;
    usr_cmd.has_side_effects = true;
    usr_cmd.disable_zig_progress = true;
    usr_cmd.setName("install-usr");

    const usr_step = b.step("install-usr", "Build ReleaseFast for the host and install to /usr (sudo/pkexec)");
    usr_step.dependOn(&usr_cmd.step);
}

const TestSteps = struct {
    run: *std.Build.Step,
    check: *std.Build.Step,
    install: *std.Build.Step,

    fn add(self: TestSteps, b: *std.Build, artifact: *std.Build.Step.Compile) void {
        const run = b.addRunArtifact(artifact);
        // Tests read the source tree (src/tests.zig lists every test file).
        run.setCwd(b.path("."));
        self.run.dependOn(&run.step);
        self.check.dependOn(&artifact.step);
        self.install.dependOn(&b.addInstallArtifact(artifact, .{ .dest_dir = .{ .override = .{ .custom = "tests" } } }).step);
    }
};

fn canLinkReleaseTarget(target: std.Build.ResolvedTarget, macos_sdk: ?[]const u8) bool {
    const t = target.result;
    if (t.os.tag == .windows) return true;
    if (t.os.tag == .macos) return @import("builtin").os.tag == .macos or macos_sdk != null;
    if (t.os.tag != .linux or @import("builtin").os.tag != .linux) return false;
    return t.abi == .gnu or t.abi == .musl;
}

fn buildExeForTarget(
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.builtin.OptimizeMode,
    macos_sdk: ?[]const u8,
) *std.Build.Step.Compile {
    const exe = b.addExecutable(.{ .name = "velocitty", .root_module = appModule(b, target, optimize, "src/main.zig", macos_sdk) });
    // Static musl cannot dlopen Peak's native window libraries. These artifacts
    // target musl distributions (e.g. Alpine) with their real runtime libraries.
    if (target.result.os.tag == .linux and target.result.abi == .musl) exe.linkage = .dynamic;
    if (target.result.os.tag == .windows) {
        exe.subsystem = .windows;
        exe.win32_manifest = b.path("assets/velocitty.manifest");
        exe.root_module.addWin32ResourceFile(.{ .file = b.path("assets/velocitty.rc"), .include_paths = &.{b.path("assets")} });
    }
    return exe;
}

fn appModule(b: *std.Build, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, root: []const u8, macos_sdk: ?[]const u8) *std.Build.Module {
    const exe_mod = b.createModule(.{
        .root_source_file = b.path(root),
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });

    addStbTrueType(exe_mod, b);
    exe_mod.addCSourceFile(.{ .file = b.path("src/platform/font.c"), .flags = &.{"-std=c99"} });
    addPeakSource(exe_mod, b, target, "vendor/godstack/Peak/peak.c");
    addMacSdk(exe_mod, b, target, macos_sdk);
    return exe_mod;
}

fn addMacSdk(mod: *std.Build.Module, b: *std.Build, target: std.Build.ResolvedTarget, macos_sdk: ?[]const u8) void {
    if (target.result.os.tag == .macos) {
        if (macos_sdk) |sdk| {
            mod.addSystemIncludePath(.{ .cwd_relative = b.fmt("{s}/usr/include", .{sdk}) });
            mod.addSystemFrameworkPath(.{ .cwd_relative = b.fmt("{s}/System/Library/Frameworks", .{sdk}) });
            mod.addLibraryPath(.{ .cwd_relative = b.fmt("{s}/usr/lib", .{sdk}) });
        }
    }
}

fn addPeakSource(mod: *std.Build.Module, b: *std.Build, target: std.Build.ResolvedTarget, source: []const u8) void {
    mod.addIncludePath(b.path("vendor/godstack/Peak"));
    // X11 and Wayland headers. After Zig's libc so host bits/math.h
    // cannot shadow the target headers. Those libraries are dlopened.
    if (target.result.os.tag == .linux) mod.addAfterIncludePath(.{ .cwd_relative = "/usr/include" });
    mod.addCSourceFile(.{
        .file = b.path(source),
        // Gaming mice can also expose /dev/input/js*: never turn their
        // global joystick events into clicks in every terminal window.
        .flags = if (target.result.os.tag == .macos)
            &.{ "-fblocks", "-std=c99", "-Wno-deprecated-declarations", "-DPEAK_NO_GAMEPAD" }
        else
            &.{ "-std=c99", "-Wno-deprecated-declarations", "-DPEAK_NO_GAMEPAD" },
        // Zig places -cflags after the file, so `-x objective-c` would be ignored.
        .language = if (target.result.os.tag == .macos) .objective_c else null,
    });
    // musl folds dl, pthread, and openpty into libc.
    if (target.result.os.tag == .linux and target.result.abi != .musl and target.result.abi != .none) {
        const lib: std.Build.Module.LinkSystemLibraryOptions = .{ .use_pkg_config = .no };
        mod.linkSystemLibrary("dl", lib);
        mod.linkSystemLibrary("pthread", lib);
        mod.linkSystemLibrary("util", lib);
    }
    if (target.result.os.tag == .macos) {
        mod.linkSystemLibrary("objc", .{});
        for ([_][]const u8{ "AppKit", "AudioToolbox", "CoreGraphics", "QuartzCore", "CoreText", "CoreFoundation" }) |framework| {
            mod.linkFramework(framework, .{});
        }
    }
    if (target.result.os.tag == .windows) {
        for ([_][]const u8{ "user32", "gdi32", "shell32", "advapi32" }) |lib| mod.linkSystemLibrary(lib, .{});
    }
}

fn addStbTrueType(mod: *std.Build.Module, b: *std.Build) void {
    mod.addIncludePath(b.path("lib"));
    const flags: []const []const u8 = &.{ "-std=c99", "-fno-sanitize=undefined" };
    mod.addCSourceFile(.{ .file = b.path("src/type/stb_truetype.c"), .flags = flags });
    mod.addCSourceFile(.{ .file = b.path("src/image.c"), .flags = flags });
}
