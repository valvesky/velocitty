#include "platform.h"

#include <assert.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <pty.h>
#include <pwd.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define LINUX_QUEUE          256
#define LINUX_MIRROR_GRAIN   (64u << 10)
#define LINUX_PATTERN_MAX    512
#define LINUX_CHILD_VARS     8
#define LINUX_FONTCONFIG     "libfontconfig.so.1"
#define LINUX_MFD_CLOEXEC    1u
#define LINUX_FC_MATCH       0
#define LINUX_FC_RESULT_OK   0
#define LINUX_CLOSE_WAIT_MS  100
#define LINUX_NOTIFY_MAX     64
#define LINUX_CLIP_MAX       (16 << 20)
#define LINUX_HYPR_REPLY     (64 << 10)
#define LINUX_HYPR_WAIT_MS   250
#define LINUX_DISPLAY_MS     500

#define LINUX_XK_SPACE        0x0020u
#define LINUX_XK_ISO_LEFT_TAB 0xfe20u
#define LINUX_XK_BACKSPACE    0xff08u
#define LINUX_XK_TAB          0xff09u
#define LINUX_XK_RETURN       0xff0du
#define LINUX_XK_ESCAPE       0xff1bu
#define LINUX_XK_HOME         0xff50u
#define LINUX_XK_LEFT         0xff51u
#define LINUX_XK_UP           0xff52u
#define LINUX_XK_RIGHT        0xff53u
#define LINUX_XK_DOWN         0xff54u
#define LINUX_XK_PAGE_UP      0xff55u
#define LINUX_XK_PAGE_DOWN    0xff56u
#define LINUX_XK_END          0xff57u
#define LINUX_XK_INSERT       0xff63u
#define LINUX_XK_KP_ENTER     0xff8du
#define LINUX_XK_KP_HOME      0xff95u
#define LINUX_XK_KP_LEFT      0xff96u
#define LINUX_XK_KP_UP        0xff97u
#define LINUX_XK_KP_RIGHT     0xff98u
#define LINUX_XK_KP_DOWN      0xff99u
#define LINUX_XK_KP_PAGE_UP   0xff9au
#define LINUX_XK_KP_PAGE_DOWN 0xff9bu
#define LINUX_XK_KP_END       0xff9cu
#define LINUX_XK_KP_INSERT    0xff9eu
#define LINUX_XK_KP_DELETE    0xff9fu
#define LINUX_XK_F1           0xffbeu
#define LINUX_XK_F12          0xffc9u
#define LINUX_XK_DELETE       0xffffu

typedef enum {
    LINUX_BACKEND_NONE,
    LINUX_BACKEND_X11,
    LINUX_BACKEND_WAYLAND,
} linux_backend;

typedef struct {
    event    e[LINUX_QUEUE];
    unsigned head;
    unsigned len;
} linux_queue;

typedef struct fc_pattern fc_pattern;

typedef struct {
    void *handle;
    int (*FcInit)(void);
    fc_pattern *(*FcNameParse)(const uint8_t *name);
    int (*FcConfigSubstitute)(void *config, fc_pattern *p, int kind);
    void (*FcDefaultSubstitute)(fc_pattern *p);
    fc_pattern *(*FcFontMatch)(void *config, fc_pattern *p, int *result);
    int (*FcPatternGetString)(const fc_pattern *p, const char *object, int n, uint8_t **s);
    int (*FcPatternGetInteger)(const fc_pattern *p, const char *object, int n, int *i);
    void (*FcPatternDestroy)(fc_pattern *p);
} linux_fontconfig;

static linux_backend linux_kind;
static linux_fontconfig linux_fc;
static pthread_once_t linux_fc_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t linux_fc_lock = PTHREAD_MUTEX_INITIALIZER;

extern char **environ;

static void
LinuxQueuePush(linux_queue *q, event ev)
{
    if (q->len == LINUX_QUEUE) {
        return;
    }
    q->e[(q->head + q->len) % LINUX_QUEUE] = ev;
    q->len++;
}

/* Before all that is queued. */
static void
LinuxQueuePushFront(linux_queue *q, event ev)
{
    if (q->len == LINUX_QUEUE) {
        return;
    }
    q->head = (q->head + LINUX_QUEUE - 1) % LINUX_QUEUE;
    q->e[q->head] = ev;
    q->len++;
}

static bool
LinuxQueuePop(linux_queue *q, event *ev)
{
    if (!q->len) {
        return false;
    }
    *ev = q->e[q->head];
    q->head = (q->head + 1) % LINUX_QUEUE;
    q->len--;
    return true;
}

static void
LinuxQueueText(linux_queue *q, const char *text, size_t n)
{
    event ev;

    if (!n || (uint8_t)text[0] < 32 || (uint8_t)text[0] == 0x7F) {
        return;
    }
    while (n) {
        size_t take = MIN(n, sizeof ev.text - 1);

        while (take < n && take && ((uint8_t)text[take] & 0xC0) == 0x80) {
            take--;
        }
        if (!take) {
            return;
        }
        memset(&ev, 0, sizeof ev);
        ev.kind = EVENT_TEXT_INPUT;
        memcpy(ev.text, text, take);
        LinuxQueuePush(q, ev);
        text += take;
        n -= take;
    }
}

static key_code
LinuxSpecialKey(uint32_t sym)
{
    if (sym >= LINUX_XK_F1 && sym <= LINUX_XK_F12) {
        return (key_code)(KEY_F1 + (sym - LINUX_XK_F1));
    }
    switch (sym) {
    case LINUX_XK_RETURN:
    case LINUX_XK_KP_ENTER: return KEY_ENTER;
    case LINUX_XK_ESCAPE: return KEY_ESCAPE;
    case LINUX_XK_BACKSPACE: return KEY_BACKSPACE;
    case LINUX_XK_TAB:
    case LINUX_XK_ISO_LEFT_TAB: return KEY_TAB;
    case LINUX_XK_UP:
    case LINUX_XK_KP_UP: return KEY_ARROW_UP;
    case LINUX_XK_DOWN:
    case LINUX_XK_KP_DOWN: return KEY_ARROW_DOWN;
    case LINUX_XK_LEFT:
    case LINUX_XK_KP_LEFT: return KEY_ARROW_LEFT;
    case LINUX_XK_RIGHT:
    case LINUX_XK_KP_RIGHT: return KEY_ARROW_RIGHT;
    case LINUX_XK_PAGE_UP:
    case LINUX_XK_KP_PAGE_UP: return KEY_PAGE_UP;
    case LINUX_XK_PAGE_DOWN:
    case LINUX_XK_KP_PAGE_DOWN: return KEY_PAGE_DOWN;
    case LINUX_XK_HOME:
    case LINUX_XK_KP_HOME: return KEY_HOME;
    case LINUX_XK_END:
    case LINUX_XK_KP_END: return KEY_END;
    case LINUX_XK_INSERT:
    case LINUX_XK_KP_INSERT: return KEY_INSERT;
    case LINUX_XK_DELETE:
    case LINUX_XK_KP_DELETE: return KEY_DELETE;
    default: return KEY_UNKNOWN;
    }
}

/* One key press, as X11 and xkbcommon both describe it: its keysym and the
 * text the layout makes of it. Printable keys become text; keys held with
 * Control, Alt or Super become the layout's byte, as on Windows. */
static void
LinuxKeyPress(linux_queue *q, uint32_t sym, key_mod m, const char *text, size_t n)
{
    key_code key = sym == LINUX_XK_SPACE ? KEY_SPACE : LinuxSpecialKey(sym);
    bool latin = (sym >= 0x20 && sym <= 0x7E) || (sym >= 0xA0 && sym <= 0xFF);
    uint32_t cp;
    event ev;

    memset(&ev, 0, sizeof ev);
    if (InputShortcut(key, m, sym >= 'A' && sym <= 'Z' ? sym + ('a' - 'A') : sym, &ev)) {
        LinuxQueuePush(q, ev);
        return;
    }
    if ((key == KEY_UNKNOWN || key == KEY_SPACE) && !m.ctrl && !m.alt && !m.super) {
        LinuxQueueText(q, text, n);
        return;
    }
    /* Other layouts give Ctrl+letter only as its control character. */
    cp = latin ? sym : n == 1 ? (uint8_t)text[0] : 0;
    if (!latin && cp < 32 && cp > 0 && m.ctrl) {
        cp += 64;
    }
    if (key != KEY_UNKNOWN || (cp > 0 && cp < 256)) {
        ev.kind = EVENT_KEY_PRESS;
        ev.key = (key_event){ .key = key, .mods = m, .cp = key == KEY_UNKNOWN || key == KEY_SPACE ? cp : 0 };
        LinuxQueuePush(q, ev);
    } else if (n > 1) {
        LinuxQueueText(q, text, n);
    }
}

static void
LinuxCloexec(int fd, bool nonblock)
{
    int flags = fcntl(fd, F_GETFD);

    if (flags >= 0) {
        fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    }
    flags = fcntl(fd, F_GETFL);
    if (nonblock && flags >= 0) {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
}

static void
LinuxSleepMs(int ms)
{
    struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };

    while (nanosleep(&t, &t) && errno == EINTR) {
    }
}

/* What this process put on the clipboard and the primary selection. */
static str_buf linux_clip[2];

/* The text pasted is next, so that no other paste can replace it before, and what was
   typed after stays after. */
static void
LinuxPushPaste(window *w, linux_queue *q)
{
    LinuxQueuePushFront(q, (event){ .kind = EVENT_PASTE, .paste = StrBufView(&w->paste) });
}

static void
LinuxResizeFb(window *w, uint32_t width, uint32_t height)
{
    ArenaRewind(&w->fb_memory, 0);
    w->fb = (framebuffer){ ArenaPush(&w->fb_memory, (size_t)width * height * sizeof *w->fb.pixels), width, height, width };
}

#include "platform_linux_x11.c"
#include "platform_linux_wayland.c"

static bool
PlatformInit(void)
{
    char buf[SPAWN_PATH_MAX];
    str v;
    bool wayland = PlatformEnvGet("WAYLAND_DISPLAY", buf, sizeof buf, &v);
    bool x11 = PlatformEnvGet("DISPLAY", buf, sizeof buf, &v);

    signal(SIGPIPE, SIG_IGN);
    if (linux_kind != LINUX_BACKEND_NONE) {
        return true;
    }
    if (PlatformEnvGet("VELOCITTY_BACKEND", buf, sizeof buf, &v)) {
        wayland = StrEq(v, STR("wayland"));
        x11 = StrEq(v, STR("x11"));
    }
    if (!wayland && !x11) {
        wayland = x11 = true;
    }
    if (wayland && WaylandInit()) {
        linux_kind = LINUX_BACKEND_WAYLAND;
    } else if (x11 && X11Init()) {
        linux_kind = LINUX_BACKEND_X11;
    } else {
        PlatformDiagnosticsReport("cannot connect to a Wayland or X11 display");
        return false;
    }
    return true;
}

static void
PlatformQuit(void)
{
    if (linux_kind == LINUX_BACKEND_WAYLAND) {
        WaylandQuit();
    } else if (linux_kind == LINUX_BACKEND_X11) {
        X11Quit();
    }
    linux_kind = LINUX_BACKEND_NONE;
    ArenaRelease(&linux_clip[CLIPBOARD_CLIPBOARD].memory);
    ArenaRelease(&linux_clip[CLIPBOARD_PRIMARY].memory);
    memset(linux_clip, 0, sizeof linux_clip);
}

static uint64_t
PlatformTime(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

static uint8_t *
PlatformMirrorMap(size_t size, size_t mirrored)
{
    long page = sysconf(_SC_PAGESIZE);
    uint8_t *base;
    void *lo, *hi;
    int fd;

    if (!mirrored || mirrored > size || (size | mirrored) % LINUX_MIRROR_GRAIN ||
        (page > 0 && (size | mirrored) % (size_t)page)) {
        return NULL;
    }
    fd = (int)syscall(SYS_memfd_create, "velocitty-ring", LINUX_MFD_CLOEXEC);
    if (fd < 0) {
        return NULL;
    }
    if (ftruncate(fd, (off_t)size) < 0) {
        close(fd);
        return NULL;
    }
    base = mmap(NULL, size + mirrored, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) {
        close(fd);
        return NULL;
    }
    lo = mmap(base, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
    hi = mmap(base + size, mirrored, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, (off_t)(size - mirrored));
    close(fd);
    if (lo == MAP_FAILED || hi == MAP_FAILED) {
        munmap(base, size + mirrored);
        return NULL;
    }
    return base;
}

static void
PlatformMirrorUnmap(uint8_t *p, size_t size, size_t mirrored)
{
    munmap(p, size + mirrored);
}

static void
PlatformFatal(const char *why)
{
    PlatformDiagnosticsReport("%s", why);
    _exit(1);
}

static uint8_t *
PlatformMemoryReserve(size_t size)
{
    void *p = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    return p == MAP_FAILED ? NULL : p;
}

static bool
PlatformMemoryCommit(uint8_t *p, size_t size)
{
    return !mprotect(p, size, PROT_READ | PROT_WRITE);
}

static void
PlatformMemoryDecommit(uint8_t *p, size_t size)
{
    if (size && mmap(p, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) {
        PlatformFatal("out of memory");
    }
}

static void
PlatformMemoryRelease(uint8_t *p, size_t size)
{
    munmap(p, size);
}

static void *
LinuxThreadMain(void *param)
{
    platform_thread *t = param;

    t->fn(t->arg);
    return NULL;
}

static bool
PlatformThreadStart(platform_thread *t, void (*fn)(void *arg), void *arg)
{
    pthread_t handle;

    assert(!t->fn);
    *t = (platform_thread){ .fn = fn, .arg = arg };
    if (pthread_create(&handle, NULL, LinuxThreadMain, t)) {
        t->fn = NULL;
        return false;
    }
    t->handle = (void *)handle;
    return true;
}

static void
PlatformThreadJoin(platform_thread *t)
{
    if (t->fn) {
        pthread_join((pthread_t)t->handle, NULL);
        *t = (platform_thread){ 0 };
    }
}

static void
PlatformThreadYield(void)
{
    sched_yield();
}

static uint8_t *
LinuxReadRegular(arena *a, int fd, size_t max, size_t *len)
{
    struct stat st;
    uint8_t *data;
    size_t n = 0, start = a->used, cap = 0;

    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || (uint64_t)st.st_size > max) {
        return NULL;
    }
    data = ArenaTryPush(a, (size_t)st.st_size + 1);
    if (!data) {
        return NULL;
    }
    for (;;) {
        ssize_t got;

        if (n == cap && !ArenaTryGrow(a, start + MAX(cap * 2, 1))) {
            return NULL;
        }
        cap = a->used - start;
        got = read(fd, data + n, cap - n);
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got < 0) {
            return NULL;
        }
        if (!got) {
            break;
        }
        n += (size_t)got;
        if (n > max) {
            return NULL;
        }
    }
    *len = n;
    return n ? data : NULL;
}

static uint8_t *
PlatformFileRead(arena *a, const char *path, size_t max, size_t *len)
{
    uint8_t *data;
    int fd;

    if (!path || path[0] != '/') {
        return NULL;
    }
    fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        return NULL;
    }
    data = LinuxReadRegular(a, fd, max, len);
    close(fd);
    return data;
}

/* Kitty's "t" medium: a file directly inside a temporary directory, with the
 * protocol's marker in its name, read once and then deleted. */
static bool
LinuxTempParent(str dir, str path)
{
    while (dir.len > 1 && dir.ptr[dir.len - 1] == '/') {
        dir.len--;
    }
    return dir.len && path.len > dir.len + 1 && StrStartsWith(path, dir) && path.ptr[dir.len] == '/' &&
           !StrContains(StrDrop(path, dir.len + 1), '/');
}

static uint8_t *
PlatformFileTakeTemp(arena *a, const char *path, const char *marker, size_t max, size_t *len)
{
    char tmpdir[SPAWN_PATH_MAX];
    str p, dir, base;
    uint8_t *data;
    int fd;

    assert(path && marker);
    p = StrCstr(path);
    base = StrFindLast(p, '/') == STR_NPOS ? p : StrDrop(p, StrFindLast(p, '/') + 1);
    if (StrFindStr(base, StrCstr(marker)) == STR_NPOS) {
        return NULL;
    }
    if (!(PlatformEnvGet("TMPDIR", tmpdir, sizeof tmpdir, &dir) && dir.ptr[0] == '/' && LinuxTempParent(dir, p)) &&
        !LinuxTempParent(STR("/tmp"), p) && !LinuxTempParent(STR("/dev/shm"), p)) {
        return NULL;
    }
    fd = open(path, O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        return NULL;
    }
    data = LinuxReadRegular(a, fd, max, len);
    close(fd);
    if (data) {
        unlink(path);
    }
    return data;
}

static bool
PlatformFileExists(const char *path)
{
    struct stat st;

    return path && path[0] == '/' && !stat(path, &st) && S_ISREG(st.st_mode);
}

static uint64_t
PlatformFileStamp(const char *path)
{
    struct stat st;
    uint64_t mtime;

    if (!path || stat(path, &st)) {
        return 0;
    }
    mtime = (uint64_t)st.st_mtim.tv_sec * 1000000000u + (uint64_t)st.st_mtim.tv_nsec;
    return NumHash(NumHash(0, mtime), (uint64_t)st.st_size);
}

static void
LinuxFontconfigLoad(void)
{
    void *h = dlopen(LINUX_FONTCONFIG, RTLD_LAZY | RTLD_LOCAL);
    linux_fontconfig fc;

    if (!h) {
        return;
    }
    memset(&fc, 0, sizeof fc);
    fc.handle = h;
    *(void **)&fc.FcInit = dlsym(h, "FcInit");
    *(void **)&fc.FcNameParse = dlsym(h, "FcNameParse");
    *(void **)&fc.FcConfigSubstitute = dlsym(h, "FcConfigSubstitute");
    *(void **)&fc.FcDefaultSubstitute = dlsym(h, "FcDefaultSubstitute");
    *(void **)&fc.FcFontMatch = dlsym(h, "FcFontMatch");
    *(void **)&fc.FcPatternGetString = dlsym(h, "FcPatternGetString");
    *(void **)&fc.FcPatternGetInteger = dlsym(h, "FcPatternGetInteger");
    *(void **)&fc.FcPatternDestroy = dlsym(h, "FcPatternDestroy");
    if (!fc.FcInit || !fc.FcNameParse || !fc.FcConfigSubstitute || !fc.FcDefaultSubstitute || !fc.FcFontMatch ||
        !fc.FcPatternGetString || !fc.FcPatternGetInteger || !fc.FcPatternDestroy || !fc.FcInit()) {
        dlclose(h);
        return;
    }
    linux_fc = fc;
}

/* The fontconfig pattern for `family` in a style. Fontconfig reads `\`, `-`,
 * `,` and `:` in a family as syntax, so they are escaped. */
static bool
LinuxFontPattern(char *buf, size_t cap, const char *family, bool bold, bool italic)
{
    size_t n = 0;
    int tail;

    for (const char *c = family; *c; c++) {
        if (strchr("\\-,:", *c) && n < cap) {
            buf[n++] = '\\';
        }
        if (n < cap) {
            buf[n++] = *c;
        }
    }
    if (n >= cap) {
        return false;
    }
    tail = stbsp_snprintf(buf + n, cap - n, "%s%s", bold ? ":weight=bold" : "", italic ? ":slant=italic" : "");
    return tail >= 0 && (size_t)tail < cap - n;
}

static bool
LinuxFontFamilyIs(const fc_pattern *match, const char *family)
{
    uint8_t *name;

    for (int i = 0; linux_fc.FcPatternGetString(match, "family", i, &name) == LINUX_FC_RESULT_OK; i++) {
        if (StrEqNoCase(StrCstr((const char *)name), StrCstr(family))) {
            return true;
        }
    }
    return false;
}

static const uint8_t *
PlatformFontLoad(arena *a, const char *family, bool bold, bool italic, bool exact, size_t max, size_t *len, uint32_t *index)
{
    char pattern[LINUX_PATTERN_MAX], path[SPAWN_PATH_MAX];
    fc_pattern *pat, *match = NULL;
    uint8_t *file = NULL, *data = NULL;
    int result = -1, face = 0, fd;

    *index = 0;
    pthread_once(&linux_fc_once, LinuxFontconfigLoad);
    if (!linux_fc.handle || !LinuxFontPattern(pattern, sizeof pattern, family ? family : "monospace", bold, italic)) {
        return NULL;
    }
    pthread_mutex_lock(&linux_fc_lock);
    pat = linux_fc.FcNameParse((const uint8_t *)pattern);
    if (pat) {
        linux_fc.FcConfigSubstitute(NULL, pat, LINUX_FC_MATCH);
        linux_fc.FcDefaultSubstitute(pat);
        match = linux_fc.FcFontMatch(NULL, pat, &result);
        linux_fc.FcPatternDestroy(pat);
    }
    if (match && result == LINUX_FC_RESULT_OK && (!exact || !family || LinuxFontFamilyIs(match, family)) &&
        linux_fc.FcPatternGetString(match, "file", 0, &file) == LINUX_FC_RESULT_OK && file &&
        stbsp_snprintf(path, sizeof path, "%s", (const char *)file) < (int)sizeof path) {
        if (linux_fc.FcPatternGetInteger(match, "index", 0, &face) != LINUX_FC_RESULT_OK) {
            face = 0;
        }
        file = (uint8_t *)path;
    } else {
        file = NULL;
    }
    if (match) {
        linux_fc.FcPatternDestroy(match);
    }
    pthread_mutex_unlock(&linux_fc_lock);
    if (!file || (fd = open(path, O_RDONLY | O_CLOEXEC)) < 0) {
        return NULL;
    }
    data = LinuxReadRegular(a, fd, max, len);
    close(fd);
    /* Fontconfig packs a variable font's named instance in the upper bits. */
    *index = data ? (uint32_t)face & 0xFFFF : 0;
    return data;
}

static bool
PlatformEnvUserPath(char *buf, size_t cap, const char *xdg, str home_rel, str rel, str *out)
{
    char base[SPAWN_PATH_MAX];
    str b;
    int n;

    if (PlatformEnvGet(xdg, base, sizeof base, &b) && b.ptr[0] == '/') {
        n = stbsp_snprintf(buf, cap, "%.*s/%.*s", (int)b.len, b.ptr, (int)rel.len, rel.ptr);
    } else if (PlatformEnvGet("HOME", base, sizeof base, &b)) {
        n = stbsp_snprintf(buf, cap, "%.*s/%.*s/%.*s", (int)b.len, b.ptr, (int)home_rel.len, home_rel.ptr, (int)rel.len, rel.ptr);
    } else {
        return false;
    }
    if (n < 0 || (size_t)n >= cap) {
        return false;
    }
    *out = (str){ buf, (size_t)n };
    return true;
}

static char platform_diag_store[2048];
static size_t platform_diag_len;
static int platform_diag_visible = -1;

static void
PlatformDiagnosticsReport(const char *fmt, ...)
{
    char msg[512];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = stbsp_vsnprintf(msg, sizeof msg - 2, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    n = MIN(n, (int)sizeof msg - 3);
    if (platform_diag_visible < 0) {
        fprintf(stderr, "velocitty: %.*s\n", n, msg);
    }
    if (platform_diag_visible > 0 || (platform_diag_visible < 0 && isatty(STDERR_FILENO))) {
        return;
    }
    memcpy(msg + n, "\r\n", 2);
    n += 2;
    if (platform_diag_len + 11 + (size_t)n > sizeof platform_diag_store) {
        return;
    }
    memcpy(platform_diag_store + platform_diag_len, "velocitty: ", 11);
    memcpy(platform_diag_store + platform_diag_len + 11, msg, (size_t)n);
    platform_diag_len += 11 + (size_t)n;
}

static str
PlatformDiagnosticsTake(void)
{
    str out = { platform_diag_store, platform_diag_len };

    platform_diag_len = 0;
    return out;
}

static int
PlatformPid(void)
{
    return (int)getpid();
}

static int
PlatformEnvSet(const char *name, const char *value)
{
    return value ? setenv(name, value, 1) : unsetenv(name);
}

static bool
PlatformEnvGet(const char *key, char *buf, size_t cap, str *out)
{
    const char *v = getenv(key);
    size_t n = v ? strlen(v) : 0;

    if (!n || n >= cap) {
        return false;
    }
    memcpy(buf, v, n + 1);
    *out = (str){ buf, n };
    return true;
}

static int
PlatformCwd(char *buf, size_t cap)
{
    return getcwd(buf, cap) ? (int)strlen(buf) : -1;
}

static int
PlatformChdir(const char *path)
{
    return chdir(path) ? -1 : 0;
}

static const char *
PlatformSpawnFindOnPath(str name, char buf[SPAWN_PATH_MAX])
{
    char path[SPAWN_PATH_MAX];
    str dirs, dir;

    if (!name.len || StrContains(name, '\0')) {
        return NULL;
    }
    if (StrContains(name, '/')) {
        return StrToCstr(name, buf, SPAWN_PATH_MAX) && !access(buf, X_OK) ? buf : NULL;
    }
    if (!PlatformEnvGet("PATH", path, sizeof path, &dirs)) {
        dirs = STR("/usr/local/bin:/usr/bin:/bin");
    }
    while (StrSplit(&dirs, ':', &dir)) {
        int n;

        if (!dir.len) {
            dir = STR(".");
        }
        n = stbsp_snprintf(buf, SPAWN_PATH_MAX, "%.*s/%.*s", (int)dir.len, dir.ptr, (int)name.len, name.ptr);
        if (n > 0 && n < SPAWN_PATH_MAX && !access(buf, X_OK)) {
            struct stat st;

            if (!stat(buf, &st) && S_ISREG(st.st_mode)) {
                return buf;
            }
        }
    }
    return NULL;
}

static void
LinuxChildCloseFds(void)
{
    if (syscall(SYS_close_range, 3u, ~0u, 0u)) {
        for (int fd = 3; fd < 4096; fd++) {
            close(fd);
        }
    }
}

static void
LinuxChildSignals(void)
{
    sigset_t none;

    for (int sig = 1; sig < 32; sig++) {
        if (sig != SIGKILL && sig != SIGSTOP) {
            signal(sig, SIG_DFL);
        }
    }
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
}

/* In a forked child: only system calls until exec, since another thread may
 * have held an allocator lock at the fork. */
static void
PlatformSpawnExec(const char *file, const char *const *argv, int stdout_fd, const char *const *envp)
{
    int null_fd;

    if (stdout_fd >= 0) {
        dup2(stdout_fd, STDOUT_FILENO);
    }
    null_fd = open("/dev/null", O_RDWR);
    if (null_fd >= 0) {
        dup2(null_fd, STDIN_FILENO);
        if (stdout_fd < 0) {
            dup2(null_fd, STDOUT_FILENO);
        }
        dup2(null_fd, STDERR_FILENO);
    }
    LinuxChildCloseFds();
    LinuxChildSignals();
    execve(file, (char *const *)argv, (char *const *)(envp ? envp : (const char *const *)environ));
    _exit(127);
}

static bool
LinuxEnvNamed(const char *entry, const char *const *names)
{
    for (; *names; names++) {
        size_t n = strlen(*names);

        if (!strncmp(entry, *names, n) && entry[n] == '=') {
            return true;
        }
    }
    return false;
}

/* The child's environment: ours, with what it says about the terminal
 * replaced. */
static char **
LinuxChildEnv(arena *a, spawn_options spawn)
{
    static const char *const replaced[] = { "TERM", "COLORTERM", "TERM_PROGRAM", "KITTY_WINDOW_ID", "KITTY_LISTEN_ON",
                                            "COLUMNS", "LINES", NULL };
    char vars[LINUX_CHILD_VARS][SPAWN_PATH_MAX];
    size_t count = 0, nvars = 0, bytes = 0;
    char **envp, *text;

    stbsp_snprintf(vars[nvars++], SPAWN_PATH_MAX, "TERM=%s", spawn.term ? spawn.term : IDENTITY_TERM);
    stbsp_snprintf(vars[nvars++], SPAWN_PATH_MAX, "COLORTERM=truecolor");
    stbsp_snprintf(vars[nvars++], SPAWN_PATH_MAX, "TERM_PROGRAM=%s", spawn.program ? spawn.program : IDENTITY_PROGRAM);
    stbsp_snprintf(vars[nvars++], SPAWN_PATH_MAX, "KITTY_WINDOW_ID=%d", (int)getpid());
    for (char **e = environ; e && *e; e++) {
        count++;
    }
    for (size_t i = 0; i < nvars; i++) {
        bytes += strlen(vars[i]) + 1;
    }
    envp = ArenaPush(a, (count + nvars + 1) * sizeof *envp);
    text = ArenaPush(a, bytes);
    count = 0;
    for (char **e = environ; e && *e; e++) {
        if (!LinuxEnvNamed(*e, replaced)) {
            envp[count++] = *e;
        }
    }
    for (size_t i = 0; i < nvars; i++) {
        size_t n = strlen(vars[i]) + 1;

        memcpy(text, vars[i], n);
        envp[count++] = text;
        text += n;
    }
    envp[count] = NULL;
    return envp;
}

static void
LinuxShell(char buf[SPAWN_PATH_MAX])
{
    struct passwd *pw;
    str v;

    if (PlatformEnvGet("SHELL", buf, SPAWN_PATH_MAX, &v)) {
        return;
    }
    pw = getpwuid(getuid());
    if (pw && pw->pw_shell && pw->pw_shell[0] && strlen(pw->pw_shell) < SPAWN_PATH_MAX) {
        strcpy(buf, pw->pw_shell);
        return;
    }
    strcpy(buf, "/bin/sh");
}

/* Cooked Unix tty: the kernel turns NL into CR NL, and erases UTF-8 one
 * character at a time. */
static void
LinuxTtyModes(int fd)
{
    struct termios tio;

    if (tcgetattr(fd, &tio)) {
        return;
    }
    tio.c_iflag |= IUTF8;
    tio.c_oflag |= OPOST | ONLCR;
    tio.c_cc[VERASE] = 0x7F;
    tcsetattr(fd, TCSANOW, &tio);
}

static void
LinuxPtyChild(int tty, const char *file, const char *const *argv, const char *cwd, char *const *envp)
{
    setsid();
    if (ioctl(tty, TIOCSCTTY, 0) < 0) {
        _exit(126);
    }
    dup2(tty, STDIN_FILENO);
    dup2(tty, STDOUT_FILENO);
    dup2(tty, STDERR_FILENO);
    LinuxChildCloseFds();
    LinuxChildSignals();
    if (cwd && chdir(cwd)) {
        _exit(126);
    }
    execve(file, (char *const *)argv, envp);
    _exit(127);
}

static int
PlatformPtyOpen(pty *p, dimensions dims, spawn_options spawn)
{
    char shell[SPAWN_PATH_MAX], found[SPAWN_PATH_MAX];
    const char *fallback[2] = { shell, NULL };
    const char *const *argv = spawn.argv;
    struct winsize ws;
    struct stat st;
    const char *file;
    char **envp;
    int master, tty;
    pid_t pid;

    assert(p->pid <= 0);
    *p = (pty){ .memory = p->memory, .fd = PLATFORM_HANDLE_INVALID };
    ArenaRewind(&p->memory, 0);
    if (!argv || !argv[0]) {
        LinuxShell(shell);
        argv = fallback;
    }
    file = PlatformSpawnFindOnPath(StrCstr(argv[0]), found);
    if (!file || (spawn.cwd && (stat(spawn.cwd, &st) || !S_ISDIR(st.st_mode)))) {
        return -1;
    }
    envp = LinuxChildEnv(&p->memory, spawn);
    memset(&ws, 0, sizeof ws);
    ws.ws_col = dims.cols ? dims.cols : 80;
    ws.ws_row = dims.rows ? dims.rows : 24;
    ws.ws_xpixel = dims.px_w;
    ws.ws_ypixel = dims.px_h;
    if (openpty(&master, &tty, NULL, NULL, &ws)) {
        return -1;
    }
    LinuxCloexec(master, true);
    LinuxCloexec(tty, false);
    LinuxTtyModes(tty);
    pid = fork();
    if (pid == 0) {
        LinuxPtyChild(tty, file, argv, spawn.cwd, envp);
    }
    close(tty);
    ArenaRewind(&p->memory, 0);
    if (pid < 0) {
        close(master);
        return -1;
    }
    p->fd = master;
    p->pid = (int)pid;
    return 0;
}

static void
PlatformPtyClose(pty *p)
{
    if (p->fd >= 0) {
        close(p->fd);
    }
    if (p->pid > 0) {
        bool reaped = false;

        kill(p->pid, SIGHUP);
        for (int ms = 0; ms < LINUX_CLOSE_WAIT_MS && !reaped; ms += 2) {
            reaped = waitpid(p->pid, NULL, WNOHANG) != 0;
            if (!reaped) {
                LinuxSleepMs(2);
            }
        }
        if (!reaped) {
            kill(p->pid, SIGKILL);
            waitpid(p->pid, NULL, 0);
        }
    }
    *p = (pty){ .memory = p->memory, .fd = PLATFORM_HANDLE_INVALID };
}

static platform_handle
PlatformPtyFd(const pty *p)
{
    return p->fd;
}

static void
PlatformPtyFlush(pty *p)
{
    assert(p->pending_offset <= p->pending_len && p->pending_len <= p->memory.used);
    while (p->fd >= 0 && p->pending_offset < p->pending_len) {
        ssize_t n = write(p->fd, p->memory.base + p->pending_offset, p->pending_len - p->pending_offset);

        if (n > 0) {
            p->pending_offset += (size_t)n;
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && errno == EAGAIN) {
            return;
        }
        break;
    }
    ArenaRewind(&p->memory, 0);
    p->pending_len = 0;
    p->pending_offset = 0;
}

/* Writes queue behind what the child has not read yet, in order, so a short
 * write never reorders keys, pastes and replies. */
static void
PlatformPtyWrite(pty *p, str bytes)
{
    if (p->fd < 0 || !bytes.len) {
        return;
    }
    if (p->pending_offset) {
        memmove(p->memory.base, p->memory.base + p->pending_offset, p->pending_len - p->pending_offset);
        p->pending_len -= p->pending_offset;
        p->pending_offset = 0;
    }
    if (!ArenaTryGrow(&p->memory, p->pending_len + bytes.len)) {
        return;
    }
    memcpy(p->memory.base + p->pending_len, bytes.ptr, bytes.len);
    p->pending_len += bytes.len;
    PlatformPtyFlush(p);
}

static void
PlatformPtySetWinsize(pty *p, dimensions dims)
{
    struct winsize ws;

    if (p->fd < 0) {
        return;
    }
    memset(&ws, 0, sizeof ws);
    ws.ws_col = dims.cols ? dims.cols : 80;
    ws.ws_row = dims.rows ? dims.rows : 24;
    ws.ws_xpixel = dims.px_w;
    ws.ws_ypixel = dims.px_h;
    ioctl(p->fd, TIOCSWINSZ, &ws);
}

static int
PlatformPtyRead(pty *p, char *dest, size_t cap)
{
    ssize_t n;

    assert(cap); /* A read of nothing would look like a hangup. */
    if (p->fd < 0) {
        return PTY_HANGUP;
    }
    do {
        n = read(p->fd, dest, MIN(cap, INT32_MAX));
    } while (n < 0 && errno == EINTR);
    if (n > 0) {
        return (int)n;
    }
    return n < 0 && errno == EAGAIN ? PTY_WOULD_BLOCK : PTY_HANGUP;
}

static int
PlatformWindowOpen(window *w, const char *title, const char *class_name, uint32_t width, uint32_t height)
{
    assert(linux_kind != LINUX_BACKEND_NONE);
    *w = (window){ .tabs = w->tabs, .memory.size = WINDOW_RESERVE };
    w->fb_memory = ArenaSplit(&w->memory, WINDOW_FB_RESERVE);
    w->paste.memory = ArenaSplit(&w->memory, WINDOW_PASTE_RESERVE);
    if (linux_kind == LINUX_BACKEND_WAYLAND) {
        return WaylandWindowOpen(w, title, class_name, width, height);
    }
    return X11WindowOpen(w, title, class_name, width, height);
}

static void
PlatformWindowClose(window *w)
{
    if (w->native && linux_kind == LINUX_BACKEND_WAYLAND) {
        WaylandWindowClose(w);
    } else if (w->native && linux_kind == LINUX_BACKEND_X11) {
        X11WindowClose(w);
    }
    ArenaRelease(&w->memory);
    memset(w, 0, sizeof *w);
}

static framebuffer *
PlatformWindowFramebuffer(window *w)
{
    return &w->fb;
}

static float
PlatformWindowScale(window *w)
{
    if (!w->native) {
        return 1.0f;
    }
    return linux_kind == LINUX_BACKEND_WAYLAND ? WaylandWindowScale(w) : X11WindowScale(w);
}

static uint32_t
PlatformWindowRefreshRate(window *w)
{
    if (!w->native) {
        return 60;
    }
    return linux_kind == LINUX_BACKEND_WAYLAND ? WaylandWindowRefreshRate(w) : 60;
}

static void
PlatformWindowPresentRect(window *w, uint32_t y, uint32_t h)
{
    framebuffer *fb = &w->fb;

    if (!w->native || !fb->pixels || y >= fb->height || !h) {
        return;
    }
    if (h > fb->height - y) {
        h = fb->height - y;
    }
    if (linux_kind == LINUX_BACKEND_WAYLAND) {
        WaylandWindowPresent(w, y, h);
    } else {
        X11WindowPresent(w, y, h);
    }
}

static void
PlatformWindowPresent(window *w)
{
    PlatformWindowPresentRect(w, 0, w->fb.height);
}

static int
PlatformWindowEventFd(window *w)
{
    if (!w->native) {
        return -1;
    }
    return linux_kind == LINUX_BACKEND_WAYLAND ? WaylandEventFd() : X11EventFd();
}

static void
PlatformWindowSetTitle(window *w, const char *title)
{
    assert(title);
    if (!w->native) {
        return;
    }
    if (linux_kind == LINUX_BACKEND_WAYLAND) {
        WaylandWindowSetTitle(w, title);
    } else {
        X11WindowSetTitle(w, title);
    }
}

static void
PlatformWindowSetClass(window *w, const char *class_name)
{
    assert(class_name);
    if (!w->native || !*class_name) {
        return;
    }
    if (linux_kind == LINUX_BACKEND_WAYLAND) {
        WaylandWindowSetClass(w, class_name);
    } else {
        X11WindowSetClass(w, class_name);
    }
}

static void
PlatformWindowSetTextInputRect(window *w, int32_t x, int32_t y, int32_t width, int32_t height)
{
    (void)w, (void)x, (void)y, (void)width, (void)height;
}

static void
PlatformWindowSetOpacity(window *w, uint8_t alpha, uint32_t bg)
{
    (void)bg;
    if (!w->native) {
        return;
    }
    if (linux_kind == LINUX_BACKEND_WAYLAND) {
        WaylandWindowSetOpacity(w, alpha);
    } else {
        X11WindowSetOpacity(w, alpha);
    }
}

static void
PlatformWindowSetPointer(window *w, cursor_shape shape)
{
    assert((unsigned)shape <= CURSOR_SHAPE_HELP);
    if (!w->native) {
        return;
    }
    if (linux_kind == LINUX_BACKEND_WAYLAND) {
        WaylandWindowSetPointer(shape);
    } else {
        X11WindowSetPointer(w, shape);
    }
}

static void
LinuxOwnClip(window *w, clipboard which, str text)
{
    if (!w->native || !StrBufSet(&linux_clip[which], text)) {
        return;
    }
    if (linux_kind == LINUX_BACKEND_WAYLAND) {
        WaylandWindowOwnClip(which);
    } else {
        X11WindowOwnClip(w, which);
    }
}

static void
PlatformWindowSetClipboard(window *w, str text)
{
    LinuxOwnClip(w, CLIPBOARD_CLIPBOARD, text);
}

static void
PlatformWindowSetPrimary(window *w, str text)
{
    LinuxOwnClip(w, CLIPBOARD_PRIMARY, text);
}

static void
PlatformWindowRequestPaste(window *w, clipboard from)
{
    assert(from == CLIPBOARD_CLIPBOARD || from == CLIPBOARD_PRIMARY);
    if (!w->native) {
        return;
    }
    if (linux_kind == LINUX_BACKEND_WAYLAND) {
        WaylandWindowRequestPaste(w, from);
    } else {
        X11WindowRequestPaste(w, from);
    }
}

static bool
PlatformWindowPollEvent(window *w, event *ev)
{
    if (!w->native) {
        return false;
    }
    return linux_kind == LINUX_BACKEND_WAYLAND ? WaylandWindowPollEvent(w, ev) : X11WindowPollEvent(w, ev);
}

static void
PlatformPtyWait(pty *p, window *w, int timeout_ms)
{
    struct pollfd pfd[3];
    int nwin = 0, n = 0;

    if (w && w->native) {
        nwin = linux_kind == LINUX_BACKEND_WAYLAND ? WaylandWaitBegin(w, pfd) : X11WaitBegin(w, pfd);
        if (nwin < 0) {
            return;
        }
        n = nwin;
    }
    assert(n < (int)(sizeof pfd / sizeof *pfd));
    if (p && p->fd >= 0) {
        pfd[n].fd = p->fd;
        pfd[n].events = (short)(POLLIN | (p->pending_offset < p->pending_len ? POLLOUT : 0));
        pfd[n].revents = 0;
        n++;
    }
    if (n && poll(pfd, (nfds_t)n, timeout_ms) < 0) {
        for (int i = 0; i < n; i++) {
            pfd[i].revents = 0;
        }
    } else if (!n && timeout_ms > 0) {
        LinuxSleepMs(timeout_ms);
    }
    if (w && w->native && linux_kind == LINUX_BACKEND_WAYLAND) {
        WaylandWaitEnd(pfd);
    }
    if (p && p->fd >= 0 && (pfd[nwin].revents & POLLOUT)) {
        PlatformPtyFlush(p);
    }
}

static pid_t linux_notify[LINUX_NOTIFY_MAX];
static bool linux_reload;

static bool
LinuxJsonFloat(str obj, str key, float *out)
{
    size_t at = StrFindStr(obj, key), n = 0;
    str rest;

    if (at == STR_NPOS) {
        return false;
    }
    rest = StrTrimLeft(StrDrop(obj, at + key.len));
    while (n < rest.len && ((!n && rest.ptr[n] == '-') || rest.ptr[n] == '.' || (rest.ptr[n] >= '0' && rest.ptr[n] <= '9'))) {
        n++;
    }
    return n && StrParseFloat(StrTake(rest, n), out);
}

/* The key's value in the focused object of a JSON array, else in the last
   object that has it. */
static bool
LinuxFocusedFloat(str json, str key, float *out)
{
    bool found = false;
    size_t i = 0;

    while (i < json.len) {
        size_t start = i;
        int depth = 0;
        str obj;

        if (json.ptr[i] != '{') {
            i++;
            continue;
        }
        while (i < json.len) {
            char c = json.ptr[i++];

            depth += c == '{' ? 1 : c == '}' ? -1 : 0;
            if (!depth) {
                break;
            }
        }
        obj = StrSlice(json, start, i);
        if (!LinuxJsonFloat(obj, key, out)) {
            continue;
        }
        found = true;
        if (StrFindStr(obj, STR("\"focused\":true")) != STR_NPOS || StrFindStr(obj, STR("\"focused\": true")) != STR_NPOS) {
            return true;
        }
    }
    return found;
}

static bool
LinuxHyprlandRequest(str request, char *reply, size_t cap, str *out)
{
    char runtime[SPAWN_PATH_MAX], instance[SPAWN_PATH_MAX];
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    size_t len = 0;
    bool ok = false;
    str r, s;
    int fd, n;

    if (!PlatformEnvGet("XDG_RUNTIME_DIR", runtime, sizeof runtime, &r) ||
        !PlatformEnvGet("HYPRLAND_INSTANCE_SIGNATURE", instance, sizeof instance, &s)) {
        return false;
    }
    n = stbsp_snprintf(addr.sun_path, sizeof addr.sun_path, "%s/hypr/%s/.socket.sock", r.ptr, s.ptr);
    if (n < 0 || (size_t)n >= sizeof addr.sun_path) {
        return false;
    }
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        return false;
    }
    if (!connect(fd, (struct sockaddr *)&addr, sizeof addr) &&
        send(fd, request.ptr, request.len, MSG_NOSIGNAL) == (ssize_t)request.len) {
        while (len < cap) {
            struct pollfd pfd = { .fd = fd, .events = POLLIN };
            int ready = poll(&pfd, 1, LINUX_HYPR_WAIT_MS);
            ssize_t got;

            if (ready < 0 && errno == EINTR) {
                continue;
            }
            if (ready <= 0) {
                break;
            }
            got = read(fd, reply + len, cap - len);
            if (got < 0 && (errno == EINTR || errno == EAGAIN)) {
                continue;
            }
            if (got <= 0) {
                ok = !got;
                break;
            }
            len += (size_t)got;
        }
    }
    close(fd);
    *out = (str){ reply, len };
    return ok;
}

static bool
LinuxScaleOk(float scale)
{
    return scale >= DESKTOP_MIN_SCALE && scale <= DESKTOP_MAX_SCALE;
}

static float
PlatformDesktopEnvScale(void)
{
    static const char *const names[] = { "GDK_SCALE", "QT_SCALE_FACTOR" };

    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        char buf[64];
        float scale;
        str value;

        if (PlatformEnvGet(names[i], buf, sizeof buf, &value) && StrParseFloat(value, &scale) && LinuxScaleOk(scale)) {
            return scale;
        }
    }
    return 1;
}

static int64_t
LinuxNowMs(void)
{
    return (int64_t)(PlatformTime() / 1000000);
}

static void
LinuxDisplayRead(desktop_display *d)
{
    static char reply[LINUX_HYPR_REPLY];
    bool has_scale = false;
    float v;
    str json;

    if (LinuxHyprlandRequest(STR("j/monitors"), reply, sizeof reply, &json)) {
        if (LinuxFocusedFloat(json, STR("\"scale\":"), &v) && LinuxScaleOk(v)) {
            d->scale = v;
            has_scale = true;
        }
        if (LinuxFocusedFloat(json, STR("\"refreshRate\":"), &v) && v >= 20 && v <= 500) {
            d->hz = (uint32_t)roundf(v);
        }
    }
    if (!has_scale) {
        d->scale = PlatformDesktopEnvScale();
    }
    d->at_ms = LinuxNowMs();
}

static desktop_display
PlatformDesktopDisplayInit(void)
{
    desktop_display d = { .scale = 1, .hz = 60 };

    LinuxDisplayRead(&d);
    return d;
}

static void
PlatformDesktopDisplayRefresh(desktop_display *d, bool force)
{
    if (force || LinuxNowMs() - d->at_ms >= LINUX_DISPLAY_MS) {
        LinuxDisplayRead(d);
    }
}

/* Run argv[0] with stdio on /dev/null. Detached, it is reparented to init,
   so it neither holds the PTY nor needs reaping; else its pid is returned. */
static pid_t
LinuxSpawn(const char *const *argv, bool detach)
{
    char path[SPAWN_PATH_MAX];
    const char *file = PlatformSpawnFindOnPath(StrCstr(argv[0]), path);
    pid_t pid = file ? fork() : -1;

    if (pid < 0) {
        return 0;
    }
    if (pid) {
        if (!detach) {
            return pid;
        }
        while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {
        }
        return 0;
    }
    if (detach) {
        setsid();
        if (fork()) {
            _exit(0);
        }
    }
    PlatformSpawnExec(file, argv, -1, NULL);
    _exit(127);
}

static void
PlatformDesktopReapNotifications(void)
{
    for (size_t i = 0; i < LINUX_NOTIFY_MAX; i++) {
        if (linux_notify[i]) {
            pid_t pid = waitpid(linux_notify[i], NULL, WNOHANG);

            if (pid > 0 || (pid < 0 && errno == ECHILD)) {
                linux_notify[i] = 0;
            }
        }
    }
}

static void
PlatformDesktopNotify(str title, str body)
{
    char title_buf[128], body_buf[512];
    const char *argv[] = { "notify-send", "--", title_buf, body_buf, NULL };

    title = title.len ? StrTake(title, sizeof title_buf - 1) : STR("Velocitty");
    body = StrTake(body, sizeof body_buf - 1);
    stbsp_snprintf(title_buf, sizeof title_buf, "%.*s", (int)title.len, title.ptr);
    stbsp_snprintf(body_buf, sizeof body_buf, "%.*s", (int)body.len, body.ptr);
    PlatformDesktopReapNotifications();
    for (size_t i = 0; i < LINUX_NOTIFY_MAX; i++) {
        if (!linux_notify[i]) {
            linux_notify[i] = LinuxSpawn(argv, false);
            return;
        }
    }
}

/* What clicking uri may hand to xdg-open: only http, https, ftp, file and
   mailto, only RFC 3986 characters. A file link must name this host: an
   empty or localhost one is what a remote shell prints too. A mailto loses
   its query (?attach=...). */
static bool
PlatformDesktopOpenTarget(str uri, str host, char *buf, size_t cap, str *out)
{
    static const char prefix[] = "file://";
    str scheme, rest, path;
    size_t slash;
    int n;

    for (size_t i = 0; i < uri.len; i++) {
        if (!UnicodeUriIsByte((uint8_t)uri.ptr[i])) {
            return false;
        }
    }
    if (!StrCut(uri, ':', &scheme, &rest)) {
        return false;
    }
    if (StrEqNoCase(scheme, STR("http")) || StrEqNoCase(scheme, STR("https")) || StrEqNoCase(scheme, STR("ftp"))) {
        *out = uri;
        return true;
    }
    if (StrEqNoCase(scheme, STR("mailto"))) {
        size_t query = StrFind(uri, '?');

        *out = query == STR_NPOS ? uri : StrTake(uri, query);
        return true;
    }
    if (!StrEqNoCase(scheme, STR("file")) || !StrStartsWith(rest, STR("//"))) {
        return false;
    }
    rest = StrDrop(rest, 2);
    slash = StrFind(rest, '/');
    if (slash == STR_NPOS || !host.len || !StrEqNoCase(StrTake(rest, slash), host)) {
        return false;
    }
    path = StrDrop(rest, slash);
    n = stbsp_snprintf(buf, cap, "%s%.*s", prefix, (int)path.len, path.ptr);
    if (n < 0 || (size_t)n >= cap) {
        return false;
    }
    *out = (str){ buf, (size_t)n };
    return true;
}

/* The percent-decoded path of a file:///path target, unless it names a file
   type the desktop may run rather than show. */
static bool
PlatformDesktopFileTarget(str target, char *buf, size_t cap, str *out)
{
    static const char *const runs[] = { "desktop", "appimage", "jar", "exe", "msi", "com", "bat", "cmd",
                                        "scr",     "ps1",      "vbs", "lnk", "run", "bin", "sh" };
    str prefix = STR("file://"), enc;
    size_t n = 0, end, dot;

    if (!StrEqNoCase(StrTake(target, prefix.len), prefix)) {
        return false;
    }
    enc = StrDrop(target, prefix.len);
    end = StrFindAny(enc, STR("?#"));
    enc = end == STR_NPOS ? enc : StrTake(enc, end);
    for (size_t i = 0; i < enc.len; i++) {
        char c = enc.ptr[i];

        if (n + 1 >= cap) {
            return false;
        }
        if (c == '%') {
            if (i + 2 >= enc.len || StrDigit(enc.ptr[i + 1], 16) < 0 ||
                StrDigit(enc.ptr[i + 2], 16) < 0) {
                return false;
            }
            c = (char)(StrDigit(enc.ptr[i + 1], 16) * 16 + StrDigit(enc.ptr[i + 2], 16));
            if (!c) {
                return false;
            }
            i += 2;
        }
        buf[n++] = c;
    }
    buf[n] = 0;
    *out = (str){ buf, n };
    dot = StrFindLast(*out, '.');
    if (dot == STR_NPOS || StrContains(StrDrop(*out, dot), '/')) {
        return true;
    }
    for (size_t i = 0; i < sizeof runs / sizeof *runs; i++) {
        if (StrEqNoCase(StrDrop(*out, dot + 1), StrCstr(runs[i]))) {
            return false;
        }
    }
    return true;
}

/* A local file must also exist and not be executable. */
static bool
LinuxOpenable(str uri, char *buf, size_t cap, str *out)
{
    char path_buf[URI_MAX_LEN + 1];
    struct utsname uts;
    struct stat st;
    str path;

    if (!PlatformDesktopOpenTarget(uri, uname(&uts) ? STR("") : StrCstr(uts.nodename), buf, cap, out)) {
        return false;
    }
    if (!StrEqNoCase(StrTake(*out, 5), STR("file:"))) {
        return true;
    }
    return PlatformDesktopFileTarget(*out, path_buf, sizeof path_buf, &path) && !stat(path.ptr, &st) &&
           (S_ISDIR(st.st_mode) || !(st.st_mode & 0111));
}

static bool
PlatformDesktopCanOpen(str uri)
{
    char buf[URI_MAX_LEN + 1];
    str target;

    return LinuxOpenable(uri, buf, sizeof buf, &target);
}

static void
PlatformDesktopOpenLink(str uri)
{
    char buf[URI_MAX_LEN + 1], arg[URI_MAX_LEN + 1];
    const char *argv[] = { "xdg-open", arg, NULL };
    str target;

    if (LinuxOpenable(uri, buf, sizeof buf, &target) && StrToCstr(target, arg, sizeof arg)) {
        LinuxSpawn(argv, true);
    }
}

static void
LinuxReloadHandler(int sig)
{
    (void)sig;
    __atomic_store_n(&linux_reload, true, __ATOMIC_RELEASE);
}

static void
PlatformDesktopInstallReloadSignal(void)
{
    struct sigaction act = { .sa_handler = LinuxReloadHandler, .sa_flags = SA_RESTART };

    sigemptyset(&act.sa_mask);
    sigaction(SIGUSR1, &act, NULL);
    sigaction(SIGUSR2, &act, NULL);
}

static bool
PlatformDesktopTakeReloadSignal(void)
{
    return __atomic_exchange_n(&linux_reload, false, __ATOMIC_ACQ_REL);
}
