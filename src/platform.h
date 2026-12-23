#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "allocators.h"
#include "str.h"

#if defined(_WIN32)
#define PLATFORM_HANDLE_INVALID ((platform_handle)(uintptr_t)-1)
#else
#define PLATFORM_HANDLE_INVALID (-1)
#endif

#define PTY_WOULD_BLOCK (-1)
#define PTY_HANGUP      (-2)
#define SPAWN_PATH_MAX  4096

/* A platform with tabs has the calls under PLATFORM_HAS_TABS below, and
   hands its messages for the strip's part of the window to tabs.h. */
#define PLATFORM_MAX_TABS 64
#if defined(_WIN32)
#define PLATFORM_HAS_TABS 1
#else
#define PLATFORM_HAS_TABS 0
#endif

/* A platform with settings has the calls under PLATFORM_HAS_SETTINGS below:
   a window of its own controls to change them in, and a way to save them. */
#define SETTINGS_MAX       16
#define SETTING_COLORS_MAX 8
#define SETTING_TEXT_MAX   2112
#if defined(_WIN32)
#define PLATFORM_HAS_SETTINGS 1
#else
#define PLATFORM_HAS_SETTINGS 0
#endif

/* Windows takes longer to start a program than to open a window, so the
   first shell starts before the window, on a thread. The window opens hidden
   and without a size, for PlatformWindowFit to give, and PlatformWindowShow
   brings it up with its first frame. It calls shown as soon as that is on
   screen, well before Windows is done showing the window. */
#if defined(_WIN32)
#define PLATFORM_LATE_SHOW 1
/* A window shows its picture, and has no pixels of its own to copy a frame to. */
#define PLATFORM_HAS_PICTURE 1
#else
#define PLATFORM_LATE_SHOW 0
#define PLATFORM_HAS_PICTURE 0
#endif

#define WHEEL_PAGE UINT8_MAX

#define DESKTOP_MIN_SCALE 0.25f
#define DESKTOP_MAX_SCALE 8.0f

#if defined(__linux__) || defined(_WIN32)
#define DESKTOP_CAN_OPEN_LINKS 1
#else
#define DESKTOP_CAN_OPEN_LINKS 0
#endif

#define WINDOW_FB_RESERVE    ((size_t)4 << 30) /* of addresses */
#define WINDOW_PASTE_RESERVE ((size_t)1 << 30)
#define WINDOW_RESERVE       ((size_t)10 << 30) /* for all of a window */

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
#if PLATFORM_HAS_TABS
    EVENT_TAB_NEW,
    EVENT_TAB_PICK,   /* Ask which shell. */
    EVENT_TAB_CLOSE,  /* at, or the one on screen if negative. */
    EVENT_TAB_SELECT, /* at, or the last if negative. */
    EVENT_TAB_CYCLE,  /* step is 1 or -1. */
#endif
#if PLATFORM_HAS_SETTINGS
    EVENT_SETTINGS_OPEN,
    EVENT_SETTINGS_APPLY, /* settings, as the user left them. */
#endif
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
    uint8_t lines; /* Of text to scroll for each step, or WHEEL_PAGE. */
} mouse_wheel;

typedef struct {
    mouse_button button;
    int32_t      x;
    int32_t      y;
    key_mod      mods;
    uint32_t     time;
} mouse_input;

typedef struct {
    int at;
    int step;
} tab_input;

typedef enum {
    SETTING_TEXT,
    SETTING_FONT,  /* text is a font family, picked from those installed. */
    SETTING_SHELL, /* text is a command line, picked from the shells installed. Empty for the default. */
    SETTING_NUMBER,
    SETTING_COLORS,
} setting_kind;

typedef struct {
    setting_kind       kind;
    const char        *label;
    char               text[SETTING_TEXT_MAX];
    float              number;
    float              min;
    float              max;
    float              step;
    uint32_t           colors[SETTING_COLORS_MAX]; /* 0xRRGGBB */
    int                colors_len;
    const char *const *names; /* Of the colors, for screen readers. The label if NULL. */
} setting;

typedef struct {
    setting list[SETTINGS_MAX];
    int     len;
} settings;

typedef struct {
    event_kind kind;
    union {
        key_event   key;
        mouse_wheel wheel;
        mouse_input mouse;
        tab_input   tab;
        clipboard   paste_from;
        str         paste;
        char        text[64];

        const settings *settings; /* The window's own: read it at once. */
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

typedef struct picture {
    const uint32_t *pixels;
    uint32_t        stride;
    uint32_t        x; /* Where it goes in the window. */
    uint32_t        y;
    uint32_t        w;
    uint32_t        h;
    uint32_t        back; /* What is around it. */
} picture;

typedef struct {
    arena        memory; /* for all of this */
    void        *native;
    framebuffer  fb;
    arena        fb_memory;
#if PLATFORM_HAS_PICTURE
    picture      picture;
#endif
    str_buf      paste; /* What the event has. */
    struct tabs *tabs;  /* Set before the window opens. */
} window;

typedef struct {
    arena           memory; /* Set before it opens, and kept. */
    void           *native;
    platform_handle fd;
    int             pid;
    size_t          pending_len; /* Of what is in memory, not yet written. */
    size_t          pending_offset;
} pty;

typedef struct {
    char name[128];
    char program[SPAWN_PATH_MAX];
    char icon[SPAWN_PATH_MAX]; /* The file that has it. */
} tab_shell;

typedef enum {
    UI_SYMBOL_NEW,
    UI_SYMBOL_SETTINGS,
    UI_SYMBOL_CLOSE,
    UI_SYMBOL_MINIMIZE,
    UI_SYMBOL_MAXIMIZE,
    UI_SYMBOL_RESTORE,
} ui_symbol;

typedef struct {
    int32_t x0;
    int32_t y0;
    int32_t x1;
    int32_t y1;
} ui_rect;

typedef struct {
    int32_t x; /* Negative off the window. */
    int32_t y;
    bool    left;
} ui_pointer;

/* Stays where it is while it runs. */
typedef struct {
    void (*fn)(void *arg); /* NULL if there is none */
    void *arg;
    void *handle;
} platform_thread;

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
    STARTUP_STATE,
    STARTUP_FRAME,
    STARTUP_PTY,
    STARTUP_KEY,
    STARTUP_OUTPUT, /* The shell's first. */
    STARTUP_PROMPT, /* The first frame with text in it. */
} startup_stage;

static bool PlatformInit(void);
static void PlatformQuit(void);

static uint64_t PlatformTime(void);
static int PlatformPid(void);
static int PlatformEnvSet(const char *name, const char *value);
static int PlatformCwd(char *buf, size_t cap);
static int PlatformChdir(const char *path);
/* size bytes of zeroed memory, then the last mirrored of them again. */
static uint8_t *PlatformMirrorMap(size_t size, size_t mirrored);
static void PlatformMirrorUnmap(uint8_t *p, size_t size, size_t mirrored);
static void PlatformFatal(const char *why) __attribute__((noreturn)); /* Say why, and quit. */
static uint8_t *PlatformMemoryReserve(size_t size); /* Addresses only. */
static bool PlatformMemoryCommit(uint8_t *p, size_t size); /* Zeroed. */
static void PlatformMemoryDecommit(uint8_t *p, size_t size);
static void PlatformMemoryRelease(uint8_t *p, size_t size);
static bool PlatformThreadStart(platform_thread *t, void (*fn)(void *arg), void *arg);
static void PlatformThreadJoin(platform_thread *t); /* if there is one */
static void PlatformThreadYield(void);
/* Into a, even if they fail. NULL for an empty file too, with a len of 0. */
static uint8_t *PlatformFileRead(arena *a, const char *path, size_t max, size_t *len);
static uint8_t *PlatformFileTakeTemp(arena *a, const char *path, const char *marker, size_t max, size_t *len);
static bool PlatformFileExists(const char *path);
static uint64_t PlatformFileStamp(const char *path);
static const uint8_t *PlatformFontLoad(arena *a, const char *family, bool bold, bool italic, bool exact, size_t max, size_t *len, uint32_t *index);

static int PlatformWindowOpen(window *w, const char *title, const char *class_name, uint32_t width, uint32_t height);
#if PLATFORM_LATE_SHOW
static int PlatformWindowFit(window *w, uint32_t width, uint32_t height);
static void PlatformWindowShow(window *w, void (*shown)(void *ctx), void *ctx);
#endif
static void PlatformWindowClose(window *w);
static framebuffer *PlatformWindowFramebuffer(window *w);
static float PlatformWindowScale(window *w); /* On Windows, without a window: the main monitor's. */
static uint32_t PlatformWindowRefreshRate(window *w);
static void PlatformWindowPresent(window *w);
static void PlatformWindowPresentRect(window *w, uint32_t y, uint32_t h);


static void PlatformWindowSetTitle(window *w, const char *title);
static void PlatformWindowSetTextInputRect(window *w, int32_t x, int32_t y, int32_t width, int32_t height);
/* How opaque the background colour bg (0xRRGGBB) is. On Linux the whole window
   fades. */
static void PlatformWindowSetOpacity(window *w, uint8_t alpha, uint32_t bg);
static void PlatformWindowSetPointer(window *w, cursor_shape shape);
static void PlatformWindowSetClipboard(window *w, str text);
static void PlatformWindowRequestPaste(window *w, clipboard from);
static bool PlatformWindowPollEvent(window *w, event *ev);

/* PTY */
static int PlatformPtyOpen(pty *p, dimensions dims, spawn_options spawn);
static void PlatformPtyClose(pty *p);
static platform_handle PlatformPtyFd(const pty *p);
static void PlatformPtyWrite(pty *p, str bytes);
static void PlatformPtyFlush(pty *p);
static void PlatformPtySetWinsize(pty *p, dimensions dims);
static int PlatformPtyRead(pty *p, char *dest, size_t cap);
static void PlatformPtyWait(pty *p, window *w, int timeout_ms);

/* Environment Variables */
static bool PlatformEnvGet(const char *key, char *buf, size_t cap, str *out);
static bool PlatformEnvUserPath(char *buf, size_t cap, const char *xdg, str home_rel, str rel, str *out);
static bool PlatformDesktopCanOpen(str uri);
static void PlatformDesktopOpenLink(str uri);
static void PlatformDiagnosticsReport(const char *fmt, ...);
static str PlatformDiagnosticsTake(void);

#if PLATFORM_HAS_TABS
static bool PlatformWindowMaximized(const window *w);
static ui_pointer PlatformWindowPointer(window *w);
static void PlatformWindowCapture(window *w, bool on);
static void PlatformWindowPush(window *w, const event *ev);
static void PlatformWindowPresentTabs(window *w, const uint32_t *pixels, uint32_t width, uint32_t height);
static int PlatformWindowPickShell(window *w, ui_rect anchor);

/* Text and symbols come as width x height bytes of coverage, icons as
   size x size premultiplied pixels. */
static void PlatformUiPrepare(window *w); /* Makes the first text quick. For any thread. */
static bool PlatformUiText(window *w, const char *text, uint8_t *mask, int32_t width, int32_t height);
static bool PlatformUiSymbol(window *w, ui_symbol symbol, uint8_t *mask, int32_t width, int32_t height);
static bool PlatformUiIcon(const char *file, int32_t size, uint32_t *pixels);

static const char *const *PlatformShellArgv(int at);
static void PlatformShellAbout(const char *const *argv, tab_shell *out);
#endif

#if PLATFORM_HAS_SETTINGS
/* Show s in a window for the user to change. What they settle on comes as an
   EVENT_SETTINGS_APPLY, maybe more than once. False if none was opened: one
   that is there already only comes to the front, and keeps what it has. */
static bool PlatformWindowOpenSettings(window *w, const settings *s);

/* Replace the file whole or not at all, and make the folders it goes in. */
static bool PlatformFileWrite(const char *path, str bytes);
#endif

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
