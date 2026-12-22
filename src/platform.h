#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "str.h"

#if defined(_WIN32)
#define PLATFORM_HANDLE_INVALID ((platform_handle)(uintptr_t)-1)
#else
#define PLATFORM_HANDLE_INVALID (-1)
#endif

#define PTY_WOULD_BLOCK (-1)
#define PTY_HANGUP      (-2)
#define SPAWN_PATH_MAX  4096

#define DESKTOP_MIN_SCALE 0.25f
#define DESKTOP_MAX_SCALE 8.0f

#if defined(__linux__) || defined(_WIN32)
#define DESKTOP_CAN_OPEN_LINKS 1
#else
#define DESKTOP_CAN_OPEN_LINKS 0
#endif

#define IDENTITY_TERM      "xterm-256color"
#define IDENTITY_PROGRAM   "velocitty"
#define IDENTITY_DA1       "\x1b[?62;22;28c"
#define IDENTITY_DA2       "\x1b[>1;000001;0c"
#define IDENTITY_DA3       "\x1bP!|464f4f54\x1b\\"
#define IDENTITY_XTVERSION "\x1bP>|ghostty\x1b\\"

#if defined(_WIN32)
typedef void *platform_handle;
#else
typedef int platform_handle;
#endif

typedef enum {
    CURSOR_SHAPE_DEFAULT,
    CURSOR_SHAPE_TEXT,
    CURSOR_SHAPE_HAND,
    CURSOR_SHAPE_WAIT,
    CURSOR_SHAPE_CROSSHAIR,
    CURSOR_SHAPE_NOT_ALLOWED,
    CURSOR_SHAPE_HELP,
} cursor_shape;

typedef struct {
    uint16_t cols;
    uint16_t rows;
    uint16_t px_w;
    uint16_t px_h;
} dimensions;

typedef struct {
    bool shift : 1;
    bool ctrl  : 1;
    bool alt   : 1;
    bool super : 1;
} key_mod;

typedef enum {
    KEY_ENTER,
    KEY_ESCAPE,
    KEY_BACKSPACE,
    KEY_TAB,
    KEY_SPACE,
    KEY_ARROW_UP,
    KEY_ARROW_DOWN,
    KEY_ARROW_LEFT,
    KEY_ARROW_RIGHT,
    KEY_PAGE_UP,
    KEY_PAGE_DOWN,
    KEY_HOME,
    KEY_END,
    KEY_INSERT,
    KEY_DELETE,
    KEY_F1,
    KEY_F2,
    KEY_F3,
    KEY_F4,
    KEY_F5,
    KEY_F6,
    KEY_F7,
    KEY_F8,
    KEY_F9,
    KEY_F10,
    KEY_F11,
    KEY_F12,
    KEY_UNKNOWN,
} key_code;

typedef enum {
    MOUSE_BUTTON_NONE,
    MOUSE_BUTTON_LEFT,
    MOUSE_BUTTON_MIDDLE,
    MOUSE_BUTTON_RIGHT,
} mouse_button;

typedef enum {
    CLIPBOARD_CLIPBOARD,
    CLIPBOARD_PRIMARY,
} clipboard;

typedef enum {
    EVENT_KEY_PRESS,
    EVENT_MOUSE_WHEEL,
    EVENT_MOUSE_DOWN,
    EVENT_MOUSE_UP,
    EVENT_MOUSE_MOVE,
    EVENT_PASTE_REQUEST,
    EVENT_COPY_REQUEST,
    EVENT_PASTE,
    EVENT_TEXT_INPUT,
    EVENT_RESIZE,
    EVENT_REDRAW,
    EVENT_FOCUS_GAINED,
    EVENT_FOCUS_LOST,
    EVENT_QUIT,
} event_kind;

typedef struct {
    key_code key;
    key_mod  mods;
    uint32_t cp;
    uint16_t vk;    /* Windows only: the rest is the native key record. */
    uint16_t scan;
    uint16_t unit;
    uint16_t state;
} key_event;

typedef struct {
    bool    up;
    int32_t x;
    int32_t y;
    key_mod mods;
    uint8_t steps;
} mouse_wheel;

typedef struct {
    mouse_button button;
    int32_t      x;
    int32_t      y;
    key_mod      mods;
    uint32_t     time;
} mouse_input;

typedef struct {
    event_kind kind;
    union {
        key_event   key;
        mouse_wheel wheel;
        mouse_input mouse;
        clipboard   paste_from;
        str         paste;
        char        text[64];
    };
} event;

typedef struct {
    uint32_t *pixels;
    uint32_t  width;
    uint32_t  height;
    uint32_t  stride;
} framebuffer;

typedef struct {
    const char *const *argv;
    const char        *cwd;
    const char        *term;
    const char        *program;
} spawn_options;

typedef struct {
    void       *native;
    framebuffer fb;
    char       *paste;
    size_t      paste_len;
} window;

typedef struct {
    void           *native;
    platform_handle fd;
    int             pid;
    uint8_t        *pending;
    size_t          pending_len;
    size_t          pending_cap;
    size_t          pending_offset;
} pty;

typedef struct platform_thread platform_thread;

typedef struct {
    float    scale;
    uint32_t hz;
    int64_t  at_ms;
} desktop_display;

typedef enum {
    STARTUP_MAIN,
    STARTUP_CONFIG,
    STARTUP_MONITOR,
    STARTUP_FONTS,
    STARTUP_WINDOW,
    STARTUP_PTY,
    STARTUP_STATE,
    STARTUP_KEY,
    STARTUP_FRAME,
} startup_stage;

static bool PlatformInit(void);
static void PlatformQuit(void);
static uint64_t PlatformTime(void);
static int PlatformPid(void);
static int PlatformEnvSet(const char *name, const char *value);
static int PlatformCwd(char *buf, size_t cap);
static int PlatformChdir(const char *path);
static uint8_t *PlatformMirrorMap(size_t size);
static void PlatformMirrorUnmap(uint8_t *p, size_t size);
static platform_thread *PlatformThreadStart(void (*fn)(void *arg), void *arg);
static void PlatformThreadJoin(platform_thread *t);
static void PlatformThreadYield(void);
static uint8_t *PlatformFileRead(const char *path, size_t max, size_t *len);
static uint8_t *PlatformFileTakeTemp(const char *path, const char *marker, size_t max, size_t *len);
static bool PlatformFileExists(const char *path);
static uint64_t PlatformFileStamp(const char *path);
static uint8_t *PlatformFontLoad(const char *family, bool bold, bool italic, bool exact, size_t max, size_t *len, uint32_t *index);

static int PlatformWindowOpen(window *w, const char *title, const char *class_name, uint32_t width, uint32_t height);
static void PlatformWindowClose(window *w);
static framebuffer *PlatformWindowFramebuffer(window *w);
static float PlatformWindowScale(window *w);
static uint32_t PlatformWindowRefreshRate(window *w);
static void PlatformWindowPresent(window *w);
static void PlatformWindowPresentRect(window *w, uint32_t y, uint32_t h);
static void PlatformWindowSetTitle(window *w, const char *title);
static void PlatformWindowSetTextInputRect(window *w, int32_t x, int32_t y, int32_t width, int32_t height);
static void PlatformWindowSetOpacity(window *w, uint8_t alpha);
static void PlatformWindowSetPointer(window *w, cursor_shape shape);
static void PlatformWindowSetClipboard(window *w, str text);
static void PlatformWindowRequestPaste(window *w, clipboard from);
static bool PlatformWindowPollEvent(window *w, event *ev);

static int PlatformPtyOpen(pty *p, dimensions dims, spawn_options spawn);
static void PlatformPtyClose(pty *p);
static platform_handle PlatformPtyFd(const pty *p);
static void PlatformPtyWrite(pty *p, str bytes);
static void PlatformPtyFlush(pty *p);
static void PlatformPtySetWinsize(pty *p, dimensions dims);
static int PlatformPtyRead(pty *p, char *dest, size_t cap);
static void PlatformPtyWait(pty *p, window *w, int timeout_ms);

static bool PlatformEnvGet(const char *key, char *buf, size_t cap, str *out);
static bool PlatformEnvUserPath(char *buf, size_t cap, const char *xdg, str home_rel, str rel, str *out);

static bool PlatformDesktopCanOpen(str uri);
static void PlatformDesktopOpenLink(str uri);

static void PlatformDiagnosticsReport(const char *fmt, ...);
static str PlatformDiagnosticsTake(void);

#if defined(__linux__)
static int PlatformWindowEventFd(window *w);
static void PlatformWindowSetClass(window *w, const char *class_name);
static void PlatformWindowSetPrimary(window *w, str text);
static const char *PlatformSpawnFindOnPath(str name, char buf[SPAWN_PATH_MAX]);
static void PlatformSpawnExec(const char *file, const char *const *argv, int stdout_fd, const char *const *envp);
static float PlatformDesktopEnvScale(void);
static desktop_display PlatformDesktopDisplayInit(void);
static void PlatformDesktopDisplayRefresh(desktop_display *d, bool force);
static void PlatformDesktopReapNotifications(void);
static void PlatformDesktopNotify(str title, str body);
static bool PlatformDesktopOpenTarget(str uri, str host, char *buf, size_t cap, str *out);
static bool PlatformDesktopFileTarget(str target, char *buf, size_t cap, str *out);
static void PlatformDesktopInstallReloadSignal(void);
static bool PlatformDesktopTakeReloadSignal(void);
#endif
