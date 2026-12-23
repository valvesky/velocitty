#include "lib/poof/poof.c"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#endif

#if defined(_WIN32)
#define APP_BIN   "velocitty.exe"
#define TEST_BIN  "tests/run.exe"
#define BENCH_BIN "velocitty-bench.exe"
#if defined(__aarch64__)
#define CONPTY_DIR     "lib/arm64"
#define PACKAGE_TRIPLE "aarch64-windows"
#define PACKAGE_ARCH   "arm64"
#define PACKAGE_MARCH  "-march=armv8-a"
#else
#define CONPTY_DIR     "lib/x64"
#define PACKAGE_TRIPLE "x86_64-windows"
#define PACKAGE_ARCH   "x64compatible"
#define PACKAGE_MARCH  "-march=x86-64-v3"
#endif
#else
#define APP_BIN   "velocitty"
#define TEST_BIN  "tests/run"
#define BENCH_BIN "velocitty-bench"
#if defined(__aarch64__)
#define PACKAGE_TRIPLE "aarch64-linux-gnu"
#define PACKAGE_MARCH  "-march=armv8-a"
#else
#define PACKAGE_TRIPLE "x86_64-linux-gnu"
#define PACKAGE_MARCH  "-march=x86-64-v3"
#endif
#endif
#define PACKAGE_DIR    "packages"
#define PACKAGE_STAGE  "obj/package"

static int Build(const char *output, const char *input, const char *resource, bool gui);

static const char *Resource(void);
static const char *Vendor(void);
#if defined(_WIN32)
static const char *Late(const char *dll, const char *functions);
#endif
static int Copy(const char *to, const char *from);
static void MakeDir(const char *path);
static bool ValidVersion(const char *v);
static const char *FindIscc(char *buf, size_t cap);
static bool PackageTests(const char *version);
static int Package(const char *version);

static int release;
static const char *march = "-march=native";

static const char *
Resource(void)
{
#if defined(_WIN32)
    if (PoofStale("velocitty.res.o", "src/velocitty.rc", "assets/velocitty.ico", "assets/velocitty.manifest") &&
        PoofCmd("windres", "src/velocitty.rc", "-O", "coff", "-o", "velocitty.res.o")) {
        exit(1);
    }
    return "velocitty.res.o";
#else
    return NULL;
#endif
}

static const char *
Vendor(void)
{
    static char obj[96];

    snprintf(obj, sizeof obj, "obj/vendor-%s.o", march + strlen("-march="));
    MakeDir("obj");
    if (PoofStale(obj, "lib/vendor.c", "lib/wuffs/wuffs.h", "lib/wuffs/wuffs-v0.4.c",
                  "lib/stb/stb_sprintf.h") &&
        PoofCompile((poof_compile_flags){
            .output = obj,
            .inputs = { "lib/vendor.c" },
            .flags = {
                "-c", "-std=gnu99", march, "-w",
#if defined(_WIN32) && defined(__x86_64__)
                "-Wa,-muse-unaligned-vector-move",
#endif
#if defined(__x86_64__) || defined(__i386__)
                "-Wa,-mbranches-within-32B-boundaries",
#endif
            },
            .optimization = 2,
        })) {
        exit(1);
    }
    return obj;
}

#if defined(_WIN32)
/* Link the functions of a DLL so that it loads at the first call. Loaded with
   the program, these would hold up every launch by milliseconds. */
static const char *
Late(const char *dll, const char *functions)
{
    static char libs[4][64];
    static int len;
    char *lib = libs[len++ % 4];
#if defined(__clang__)
    /* LLVM's dlltool cannot make such a library, but its linker needs none. */
    (void)functions;
    snprintf(lib, sizeof libs[0], "-Wl,--delayload=%s.dll,-l%s", dll, dll);
#else
    char def[64];
    FILE *f;

    snprintf(lib, sizeof libs[0], "obj/late-%s.a", dll);
    snprintf(def, sizeof def, "obj/late-%s.def", dll);
    MakeDir("obj");
    if (!PoofStale(lib, "build.c")) {
        return lib;
    }
    f = fopen(def, "w");
    if (!f) {
        exit(1);
    }
    fprintf(f, "LIBRARY %s.dll\nEXPORTS\n%s", dll, functions);
    if (fclose(f) || PoofCmd("dlltool", "-d", def, "-y", lib)) {
        exit(1);
    }
#endif
    return lib;
}
#endif

static int
Copy(const char *to, const char *from)
{
    char buf[1 << 16];
    FILE *in, *out;
    size_t n;
    int err = 0;

    if (!PoofStale(to, from)) {
        return 0;
    }
    printf("[poof] copy %s -> %s\n", from, to);
    in = fopen(from, "rb");
    out = in ? fopen(to, "wb") : NULL;
    if (!out) {
        if (in) {
            fclose(in);
        }
        return 1;
    }
    while ((n = fread(buf, 1, sizeof buf, in))) {
        if (fwrite(buf, 1, n, out) != n) {
            err = 1;
            break;
        }
    }
    err |= ferror(in);
    fclose(in);
    err |= fclose(out) != 0;
    return err;
}

static void
MakeDir(const char *path)
{
#if defined(_WIN32)
    _mkdir(path);
#else
    mkdir(path, 0755);
#endif
}

static bool
ValidVersion(const char *v)
{
    if (!v || !*v) {
        return false;
    }
    for (; *v; v++) {
        if (!strchr("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-+", *v)) {
            return false;
        }
    }
    return true;
}

static const char *
FindIscc(char *buf, size_t cap)
{
    static const char *const roots[] = { "ProgramFiles(x86)", "ProgramFiles", "LOCALAPPDATA" };
    static const char *const subs[] = { "\\Inno Setup 6\\ISCC.exe", "\\Inno Setup 6\\ISCC.exe",
                                        "\\Programs\\Inno Setup 6\\ISCC.exe" };

    for (size_t i = 0; i < sizeof roots / sizeof *roots; i++) {
        const char *root = getenv(roots[i]);
        FILE *f;

        if (!root || (size_t)snprintf(buf, cap, "%s%s", root, subs[i]) >= cap) {
            continue;
        }
        f = fopen(buf, "rb");
        if (f) {
            fclose(f);
            return buf;
        }
    }
    return "ISCC";
}

/* Test the build a package gets: portable flags, not this machine's. */
static bool
PackageTests(const char *version)
{
    if (!ValidVersion(version)) {
        fprintf(stderr, "usage: ./build package <version>   (e.g. ./build package 2.0.0)\n");
        return false;
    }
    release = 1;
    march = PACKAGE_MARCH;
    if (Build(TEST_BIN, "tests/run.c", NULL, false) || PoofCmd("./" TEST_BIN)) {
        fprintf(stderr, "[poof] tests failed for %s, not packaging\n", PACKAGE_MARCH);
        return false;
    }
    return true;
}

static int
Package(const char *version)
{
#if defined(_WIN32)
    static const char *const files[] = {
        "LICENSE",
        "lib/ConPTY-LICENSE",
        CONPTY_DIR "/conpty.dll",
        CONPTY_DIR "/OpenConsole.exe",
    };
    char name[128], stage[256], file[320], zip[320], tar[320], iscc[512];
    char def_version[160], def_source[300], def_output[300], def_name[200], def_arch[64];
    const char *root = getenv("SystemRoot");

    if (!PackageTests(version)) {
        return 1;
    }
    snprintf(name, sizeof name, "velocitty-%s-" PACKAGE_TRIPLE, version);
    snprintf(stage, sizeof stage, PACKAGE_STAGE "/%s", name);
    MakeDir("obj");
    MakeDir(PACKAGE_STAGE);
    MakeDir(stage);
    MakeDir(PACKAGE_DIR);
    snprintf(file, sizeof file, "%s/velocitty.exe", stage);
    if (Build(file, "src/main.c", Resource(), true)) {
        return 1;
    }
    snprintf(file, sizeof file, "%s/lib", stage);
    MakeDir(file);
    snprintf(file, sizeof file, "%s/" CONPTY_DIR, stage);
    MakeDir(file);
    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        snprintf(file, sizeof file, "%s/%s", stage, files[i]);
        if (Copy(file, files[i])) {
            return 1;
        }
    }
    snprintf(zip, sizeof zip, PACKAGE_DIR "/%s.zip", name);
    snprintf(tar, sizeof tar, "%s\\System32\\tar.exe", root ? root : "C:\\Windows");
    remove(zip);
    if (PoofCmd(tar, "-a", "-c", "-f", zip, "-C", PACKAGE_STAGE, name)) {
        return 1;
    }
    snprintf(def_version, sizeof def_version, "/DAppVersion=%s", version);
    snprintf(def_source, sizeof def_source, "/DSourceDir=..\\%s", stage);
    snprintf(def_output, sizeof def_output, "/DOutputDir=%s", "..\\" PACKAGE_DIR);
    snprintf(def_name, sizeof def_name, "/DOutputName=%s-setup", name);
    snprintf(def_arch, sizeof def_arch, "/DArchitectures=%s", PACKAGE_ARCH);
    for (char *c = def_source + strlen("/DSourceDir="); *c; c++) {
        *c = *c == '/' ? '\\' : *c;
    }
    if (PoofCmd(FindIscc(iscc, sizeof iscc), def_version, def_source, def_output, def_name, def_arch,
                "scripts/windows.iss")) {
        fprintf(stderr, "[poof] Inno Setup 6 (ISCC.exe) is required for the installer; %s was still written\n", zip);
        return 1;
    }
    printf("[poof] wrote %s and " PACKAGE_DIR "/%s-setup.exe\n", zip, name);
    return 0;
#else
    static const char *const files[][2] = {
        { "Makefile", "scripts/linux-package.mk" },
        { "LICENSE", "LICENSE" },
        { "example.config.toml", "assets/example.config.toml" },
        { "share/applications/velocitty.desktop", "assets/velocitty.desktop" },
        { "share/icons/hicolor/128x128/apps/velocitty.png", "assets/sprite.png" },
        { "share/man/man1/velocitty.1", "assets/velocitty.1" },
    };
    static const char *const dirs[] = {
        "", "/bin", "/share", "/share/applications", "/share/icons", "/share/icons/hicolor",
        "/share/icons/hicolor/128x128", "/share/icons/hicolor/128x128/apps", "/share/man", "/share/man/man1",
    };
    char name[128], stage[256], file[384], tar[320];

    if (!PackageTests(version)) {
        return 1;
    }
    snprintf(name, sizeof name, "velocitty-%s-" PACKAGE_TRIPLE, version);
    snprintf(stage, sizeof stage, PACKAGE_STAGE "/%s", name);
    MakeDir("obj");
    MakeDir(PACKAGE_STAGE);
    MakeDir(PACKAGE_DIR);
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) {
        snprintf(file, sizeof file, "%s%s", stage, dirs[i]);
        MakeDir(file);
    }
    snprintf(file, sizeof file, "%s/bin/velocitty", stage);
    if (Build(file, "src/main.c", NULL, false)) {
        return 1;
    }
    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        snprintf(file, sizeof file, "%s/%s", stage, files[i][0]);
        if (Copy(file, files[i][1])) {
            return 1;
        }
    }
    snprintf(tar, sizeof tar, PACKAGE_DIR "/%s.tar.gz", name);
    if (PoofCmd("tar", "--owner=0", "--group=0", "--numeric-owner", "-czf", tar, "-C", PACKAGE_STAGE, name)) {
        return 1;
    }
    printf("[poof] wrote %s\n", tar);
    return 0;
#endif
}

static int
Build(const char *output, const char *input, const char *resource, bool gui)
{
    return PoofCompile((poof_compile_flags){
        .output = output,
        .inputs = {
            input, Vendor(),
#if defined(_WIN32)
            Late("comdlg32", "ChooseColorW\n"),
            Late("dwmapi", "DwmSetWindowAttribute\nDwmEnableBlurBehindWindow\n"),
            Late("shell32", "DragQueryFileW\nSHAppBarMessage\nSHDefExtractIconW\nShellExecuteW\n"),
            Late("uxtheme", "SetWindowTheme\n"),
#endif
            resource,
        },
        .includes = { "src" },
        .defines = { release ? "NDEBUG" : "DEBUG" },
        .flags = {
            "-std=gnu99", march, "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-ffp-contract=off",
            "-isystem", "lib/wuffs",
            "-isystem", "lib/stb",
#if defined(_WIN32) && defined(__x86_64__)
            "-Wa,-muse-unaligned-vector-move",
#endif
#if defined(__x86_64__) || defined(__i386__)
            "-Wa,-mbranches-within-32B-boundaries",
#endif
#if defined(__APPLE__)
            "-framework", "AppKit", "-framework", "AudioToolbox", "-framework", "CoreGraphics",
            "-framework", "QuartzCore", "-framework", "CoreText", "-framework", "CoreFoundation",
#endif
#if defined(_WIN32)
            gui ? "-mwindows" : NULL,
#endif
        },
#if defined(_WIN32)
        .libs = { "user32", "gdi32", "kernel32", "onecore_apiset", "onecore", "imm32", "delayimp" },
#elif defined(__APPLE__)
        .libs = { "objc", "m", "pthread" },
#else
        .libs = { "m", "dl", "pthread", "util" },
#endif
        .optimization = release ? 2 : 0,
        .debug = !release,
    });
}

int
main(int argc, char **argv)
{
    POOF_REBUILD_URSELF(argc, argv);

    if (argc > 1 && !strcmp(argv[1], "test")) {
        if (Build(TEST_BIN, "tests/run.c", NULL, false)) {
            return 1;
        }
        return PoofCmd("./" TEST_BIN) != 0;
    }
    if (argc > 1 && !strcmp(argv[1], "package")) {
        return Package(argc > 2 ? argv[2] : NULL);
    }
    if (argc > 1 && !strcmp(argv[1], "bench")) {
        release = 1;
        return Build(BENCH_BIN, "src/bench.c", Resource(), false);
    }
    release = argc > 1 && !strcmp(argv[1], "release");
    if (Build(APP_BIN, "src/main.c", Resource(), release)) {
        return 1;
    }
    if (argc > 1 && !strcmp(argv[1], "run")) {
        return PoofCmd("./" APP_BIN) != 0;
    }
    return 0;
}
