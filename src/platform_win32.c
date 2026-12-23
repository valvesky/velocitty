#include "platform.h"
#include "simd.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#undef _WIN32_WINNT
#define _WIN32_WINNT  0x0A00
#undef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000007
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <imm.h>
#include <shellapi.h>
#include <shlobj.h>
#include <uxtheme.h>

#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define WIN32_CLASS                    L"velocitty"
#define WIN32_QUEUE                    256
#define WIN32_PIPE_BUFFER              (4u << 20)
#define WIN32_WRITE_RING               (1u << 20)
#define WIN32_INPUT_BUFFER             (64u << 10)
#define WIN32_READ_AHEAD               (64u << 10)
#define WIN32_FONT_FILES               64
#define WIN32_FONT_TABLES              128
#define WIN32_CMDLINE                  32768
#define WIN32_ICON_ID                  1
#define WIN32_MANIFEST_ID              2
#define WIN32_BATCH_100NS              10000
#define WIN32_FILE_PATH                4096
#if defined(__aarch64__)
#define WIN32_LIB                      L"lib\\arm64\\"
#else
#define WIN32_LIB                      L"lib\\x64\\"
#endif

/* GDI+'s flat API, which has no C header. */
#define WIN32_GDIPLUS_API(X)                                                                                                      \
    X(GdiplusStartup, (ULONG_PTR *, const win32_gdiplus_input *, void *))                                                         \
    X(GdipCreateBitmapFromHBITMAP, (HBITMAP, HPALETTE, void **))                                                                  \
    X(GdipSaveImageToFile, (void *, const WCHAR *, const GUID *, const void *))                                                   \
    X(GdipDisposeImage, (void *))                                                                                                 \
    X(GdiplusShutdown, (ULONG_PTR))

typedef HRESULT(WINAPI *win32_create_pc)(COORD, HANDLE, HANDLE, DWORD, void **);
typedef HRESULT(WINAPI *win32_resize_pc)(void *, COORD);
typedef void(WINAPI *win32_close_pc)(void *);
typedef int(WINAPI *win32_set_app_mode)(int);

typedef struct {
    UINT32 version;
    void  *debug;
    BOOL   no_thread;
    BOOL   no_codecs;
} win32_gdiplus_input;

/* What the tab strip is drawn with, in the monitor's scale. */
typedef struct {
    UINT      dpi;
    HFONT     text; /* The fonts are NULL until something is drawn with them. */
    HFONT     symbols;
    HFONT     symbols_large;
    HDC       dc;
    HBITMAP   bitmap;
    uint32_t *pixels;
    int       width;
    int       height;
} win32_ui;

/* The settings window. hwnd is NULL while there is none. */
typedef struct {
    HWND     hwnd;
    settings values;
    HFONT    font;
    HBRUSH   back; /* The brushes are for the dark theme only. */
    HBRUSH   field;
    bool     dark;
} win32_settings;

typedef struct {
    HWND     hwnd;
    HDC      hdc;
    window  *owner;
    event    queue[WIN32_QUEUE];
    unsigned head;
    unsigned len;
    WCHAR    high_surrogate;
    bool key_taken; /* The last key-down was sent as a key: skip its WM_CHAR. */
    int      wheel;
    HCURSOR  cursor;
    RECT     ime;
    bool     ime_set;
    bool     presented;
    void   (*shown)(void *ctx);
    void    *shown_ctx;
    platform_thread late;
    win32_ui ui;
    win32_settings settings;
    uint8_t   alpha;   /* Of the background: below 255 it shows what is behind. */
    uint32_t  key;     /* The background colour, 0xRRGGBB. */
    arena     blended; /* Rows of the framebuffer with alpha, while see-through. */
} win32_window;

typedef struct {
    HANDLE           proc;
    HANDLE           in_w;
    HANDLE           out_r;
    HANDLE           closer;
    HANDLE           ready;
    HANDLE           timer; /* Finer than the system's timeouts. */
    HANDLE           rdone;
    HANDLE           wdone;
    void            *pc;
    OVERLAPPED       ahead; /* A read into rbuf, for while there is nothing to do. */
    OVERLAPPED       rov;
    OVERLAPPED       wov;
    bool             reading; /* ahead is under way. */
    bool             writing; /* wov is, with what is at whead. */
    bool             streaming;
    bool             eof;
    bool             closing;
    uint8_t         *rbuf;
    size_t           roff;
    size_t           rlen;
    uint8_t         *wbuf;
    size_t           whead;
    size_t           wlen;
    bool             wclosed;
} win32_pty;

static LARGE_INTEGER win32_freq;
static win32_create_pc win32_CreatePseudoConsole;
static win32_resize_pc win32_ResizePseudoConsole;
static win32_close_pc win32_ClosePseudoConsole;
static WCHAR win32_conpty[MAX_PATH];


static bool
Win32Utf8To16(const char *s, WCHAR *out, int cap)
{
    if (!s) {
        out[0] = 0;
        return true;
    }
    return MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap) > 0;
}

static int
Win32Utf16To8(const WCHAR *s, int len, char *out, size_t cap)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, s, len, out, (int)cap, NULL, NULL);

    return MAX(n, 0);
}

static key_mod
Win32Mods(void)
{
    key_mod m = { 0 };

    m.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    m.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    m.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    m.super = ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) != 0;
    if ((GetKeyState(VK_RMENU) & 0x8000) && m.ctrl) {
        m.ctrl = false;
        m.alt = false;
    }
    return m;
}

static key_code
Win32SpecialKey(WPARAM vk)
{
    switch (vk) {
    case VK_RETURN: return KEY_ENTER;
    case VK_ESCAPE: return KEY_ESCAPE;
    case VK_BACK: return KEY_BACKSPACE;
    case VK_TAB: return KEY_TAB;
    case VK_UP: return KEY_ARROW_UP;
    case VK_DOWN: return KEY_ARROW_DOWN;
    case VK_LEFT: return KEY_ARROW_LEFT;
    case VK_RIGHT: return KEY_ARROW_RIGHT;
    case VK_PRIOR: return KEY_PAGE_UP;
    case VK_NEXT: return KEY_PAGE_DOWN;
    case VK_HOME: return KEY_HOME;
    case VK_END: return KEY_END;
    case VK_INSERT: return KEY_INSERT;
    case VK_DELETE: return KEY_DELETE;
    default:
        if (vk >= VK_F1 && vk <= VK_F12) {
            return (key_code)(KEY_F1 + (vk - VK_F1));
        }
        return KEY_UNKNOWN;
    }
}

static void
Win32Push(win32_window *w, event ev)
{
    if (w->len == WIN32_QUEUE) {
        return;
    }
    w->queue[(w->head + w->len) % WIN32_QUEUE] = ev;
    w->len++;
}

/* The text pasted is next, so that no other paste can replace it before, and what was
   typed after stays after. */
static void
Win32PushPaste(win32_window *w)
{
    if (w->len == WIN32_QUEUE) {
        return;
    }
    w->head = (w->head + WIN32_QUEUE - 1) % WIN32_QUEUE;
    w->queue[w->head] = (event){ .kind = EVENT_PASTE, .paste = StrBufView(&w->owner->paste) };
    w->len++;
}

static bool
Win32Resize(win32_window *w, uint32_t width, uint32_t height)
{
    framebuffer *fb = &w->owner->fb;

    assert(width && height);
    if (width == fb->width && height == fb->height) {
        return false;
    }
    fb->width = width;
    fb->height = height;
    fb->stride = width;
    w->owner->picture = (picture){ 0 }; /* It was for the old size. */
    return true;
}

static bool
Win32KeyDown(WPARAM vk, LPARAM lparam, event *ev)
{
    key_mod m = Win32Mods();
    key_code key = vk == VK_SPACE ? KEY_SPACE : Win32SpecialKey(vk);
    UINT code = MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_CHAR) & 0x7FFFFFFF, scan = (lparam >> 16) & 0xFF;
    WCHAR unit[8] = { 0 };
    BYTE keys[256];
    int n;
    uint32_t letter = vk >= 'A' && vk <= 'Z' ? (uint32_t)vk + 32 : vk >= '0' && vk <= '9' ? (uint32_t)vk : vk == VK_OEM_COMMA ? ',' : 0;

    if (InputShortcut(key, m, letter, ev) || InputTabShortcut(key, m, letter, ev)) {
        return true;
    }
    if (!m.ctrl && !m.alt && !m.super && (key == KEY_UNKNOWN || key == KEY_SPACE)) {
        return false;
    }
    if (key == KEY_UNKNOWN && !code) {
        return false;
    }
    /* Flag 4 leaves the layout's pending dead key alone. */
    n = GetKeyboardState(keys) ? ToUnicode((UINT)vk, scan, keys, unit, 8, 4) : 0;
    if (key == KEY_UNKNOWN && m.ctrl && m.alt && (n < 0 || (n > 0 && unit[0] >= 32))) {
        return false; /* Ctrl+Alt standing in for AltGr: WM_CHAR brings the text. */
    }
    ev->kind = EVENT_KEY_PRESS;
    ev->key = (key_event){
        .key = key,
        .mods = m,
        .cp = key == KEY_SPACE ? ' ' : key == KEY_UNKNOWN ? (uint32_t)(UINT_PTR)CharLowerW((LPWSTR)(UINT_PTR)code) : 0,
        .vk = (uint16_t)vk,
        .scan = (uint16_t)scan,
        .unit = n > 0 ? unit[0] : 0,
        .state = (uint16_t)((m.shift ? SHIFT_PRESSED : 0) | (m.ctrl ? LEFT_CTRL_PRESSED : 0) | (m.alt ? LEFT_ALT_PRESSED : 0) |
                            ((lparam >> 24) & 1 ? ENHANCED_KEY : 0) | (GetKeyState(VK_CAPITAL) & 1 ? CAPSLOCK_ON : 0) |
                            (GetKeyState(VK_NUMLOCK) & 1 ? NUMLOCK_ON : 0)),
    };
    return true;
}

static void Win32ImeApply(win32_window *ww);
static bool Win32FontFaceMatches(HDC dc, const WCHAR *name, const WCHAR *actual);
static void Win32Present(win32_window *ww, const uint32_t *pixels, int x, int y, uint32_t width, uint32_t height, uint32_t stride);
static void Win32PresentFirst(win32_window *ww);

#include "platform_win32_shells.c"
#include "platform_win32_frame.c"
#include "platform_win32_settings.c"

static LRESULT CALLBACK
Win32WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    win32_window *w;
    LRESULT res;
    event ev;

    if (msg == WM_NCCREATE) {
        w = ((CREATESTRUCTW *)lparam)->lpCreateParams;
        w->hwnd = hwnd;
        Win32UiRescale(w, GetDpiForWindow(hwnd));
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)w);
    }
    w = (win32_window *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!w) {
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    if (Win32FrameMessage(w, msg, wparam, lparam, &res)) {
        return res;
    }
    memset(&ev, 0, sizeof ev);
    switch (msg) {
    case WM_CLOSE:
        if (!Win32FrameConfirm(w)) {
            return 0;
        }
        ev.kind = EVENT_QUIT;
        Win32Push(w, ev);
        return 0;
    case WM_SIZE:
        if (wparam != SIZE_MINIMIZED && LOWORD(lparam) && HIWORD(lparam)) {
            int height = HIWORD(lparam) - TabsHeight(w->owner);

            TabsResize(w->owner, LOWORD(lparam));
            if (Win32Resize(w, LOWORD(lparam), height > 1 ? (uint32_t)height : 1)) {
                ev.kind = EVENT_RESIZE;
                Win32Push(w, ev);
            }
        }
        return 0;
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)lparam;

        Win32UiRescale(w, LOWORD(wparam));
        SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (msg == WM_SYSKEYDOWN && (wparam == VK_F4 || wparam == VK_SPACE)) {
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        }
        w->key_taken = Win32KeyDown(wparam, lparam, &ev);
        if (w->key_taken) {
            Win32Push(w, ev);
        }
        return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (wparam == VK_F4 || wparam == VK_SPACE) {
            return DefWindowProcW(hwnd, msg, wparam, lparam);
        }
        return 0;
    case WM_SYSCHAR:
        return wparam == ' ' ? DefWindowProcW(hwnd, msg, wparam, lparam) : 0;
    case WM_CHAR: {
        WCHAR chars[2] = { (WCHAR)wparam, 0 };
        int count = 1;
        int n;

        if (chars[0] >= 0xD800 && chars[0] <= 0xDBFF) {
            w->high_surrogate = chars[0];
            return 0;
        }
        if (w->high_surrogate && chars[0] >= 0xDC00 && chars[0] <= 0xDFFF) {
            chars[1] = chars[0];
            chars[0] = w->high_surrogate;
            count = 2;
        }
        w->high_surrogate = 0;
        if (w->key_taken || chars[0] < 32 || chars[0] == 0x7F) {
            return 0;
        }
        n = Win32Utf16To8(chars, count, ev.text, sizeof ev.text - 1);
        if (n > 0) {
            ev.kind = EVENT_TEXT_INPUT;
            ev.text[n] = 0;
            Win32Push(w, ev);
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt = { (short)LOWORD(lparam), (short)HIWORD(lparam) };
        int delta = (short)HIWORD(wparam);
        UINT lines = 3;

        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0); /* WHEEL_PAGESCROLL is above any other. */
        if ((delta > 0 && w->wheel < 0) || (delta < 0 && w->wheel > 0)) {
            w->wheel = 0;
        }
        w->wheel += delta;
        ScreenToClient(hwnd, &pt);
        while (w->wheel >= WHEEL_DELTA || w->wheel <= -WHEEL_DELTA) {
            ev.kind = EVENT_MOUSE_WHEEL;
            ev.wheel = (mouse_wheel){ w->wheel > 0, pt.x, pt.y - TabsHeight(w->owner), Win32Mods(), 1,
                                      (uint8_t)MIN(lines, WHEEL_PAGE) };
            Win32Push(w, ev);
            w->wheel += w->wheel > 0 ? -WHEEL_DELTA : WHEEL_DELTA;
        }
        return 0;
    }
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP: {
        mouse_input mi = { MOUSE_BUTTON_LEFT, (short)LOWORD(lparam), (short)HIWORD(lparam) - TabsHeight(w->owner), Win32Mods(),
                           (uint32_t)(PlatformTime() / 1000000) };

        if (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) {
            mi.button = MOUSE_BUTTON_RIGHT;
        } else if (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP) {
            mi.button = MOUSE_BUTTON_MIDDLE;
        }
        if (msg == WM_MOUSEMOVE) {
            ev.kind = EVENT_MOUSE_MOVE;
            mi.button = MOUSE_BUTTON_NONE;
        } else if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN) {
            ev.kind = EVENT_MOUSE_DOWN;
            SetCapture(hwnd);
        } else {
            ev.kind = EVENT_MOUSE_UP;
            if (!(wparam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON))) {
                ReleaseCapture();
            }
        }
        ev.mouse = mi;
        Win32Push(w, ev);
        return 0;
    }
    case WM_ACTIVATE:
        /* The window is up, and what comes next, loading the input method,
           is slow: do not leave it empty until then. */
        if (LOWORD(wparam)) {
            Win32PresentFirst(w);
        }
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        ev.kind = msg == WM_SETFOCUS ? EVENT_FOCUS_GAINED : EVENT_FOCUS_LOST;
        Win32Push(w, ev);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;

        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        TabsDraw(w->owner);
        ev.kind = EVENT_REDRAW;
        Win32Push(w, ev);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SETCURSOR:
        if (LOWORD(lparam) == HTCLIENT && w->cursor) {
            SetCursor(PlatformWindowPointer(w->owner).y < TabsHeight(w->owner) ? LoadCursorW(NULL, (LPCWSTR)IDC_ARROW) : w->cursor);
            return TRUE;
        }
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    case WM_IME_STARTCOMPOSITION:
        Win32ImeApply(w);
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    default:
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

static void
Win32Fatal(const WCHAR *path, const WCHAR *why)
{
    WCHAR msg[MAX_PATH + 256];

    swprintf(msg, sizeof msg / sizeof *msg, L"%ls\n\n%ls\n\nReinstall Velocitty to restore it.", path, why);
    MessageBoxW(NULL, msg, L"Velocitty cannot start", MB_OK | MB_ICONERROR);
    ExitProcess(1);
}

/* conpty.dll starts the OpenConsole.exe beside it. */
static void
Win32ConptyFind(void)
{
    WCHAR *path = win32_conpty;
    DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);

    while (n && path[n - 1] != L'\\' && path[n - 1] != L'/') {
        n--;
    }
    if (!n || n + wcslen(WIN32_LIB L"OpenConsole.exe") >= MAX_PATH) {
        Win32Fatal(L"conpty.dll", L"The install folder path is too long.");
    }
    wcscpy(path + n, WIN32_LIB L"OpenConsole.exe");
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
        Win32Fatal(path, L"This file is missing. Velocitty needs the lib folder next to velocitty.exe.");
    }
    wcscpy(path + n, WIN32_LIB L"conpty.dll");
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
        Win32Fatal(path, L"This file is missing. Velocitty needs the lib folder next to velocitty.exe.");
    }
}

/* The first shell loads it, to not hold up the window. */
static void
Win32ConptyLoad(void)
{
    HMODULE conpty;

    assert(win32_conpty[0]); /* PlatformInit found it. */
    if (win32_CreatePseudoConsole) {
        return;
    }
    conpty = LoadLibraryExW(win32_conpty, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!conpty) {
        Win32Fatal(win32_conpty, L"This file cannot be loaded.");
    }
    win32_ResizePseudoConsole = (win32_resize_pc)(void *)GetProcAddress(conpty, "ResizePseudoConsole");
    win32_ClosePseudoConsole = (win32_close_pc)(void *)GetProcAddress(conpty, "ClosePseudoConsole");
    win32_CreatePseudoConsole = (win32_create_pc)(void *)GetProcAddress(conpty, "CreatePseudoConsole");
    if (!win32_CreatePseudoConsole || !win32_ResizePseudoConsole || !win32_ClosePseudoConsole) {
        Win32Fatal(win32_conpty, L"This file is not a supported ConPTY build.");
    }
}

/* What the window can do without at first: its icons, and dark menus. DLLs
   load one at a time, so that loading these any sooner, even on a thread,
   would hold up the first frame. */
static void
Win32Late(void *arg)
{
    HWND hwnd = arg;
    HINSTANCE self = GetModuleHandleW(NULL);
    HMODULE theme = LoadLibraryExW(L"uxtheme.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    win32_set_app_mode set_app_mode = theme ? (win32_set_app_mode)(void *)GetProcAddress(theme, MAKEINTRESOURCEA(135)) : NULL;
    HANDLE icon, icon_small;

    /* SetPreferredAppMode(AllowDark) has no name or header, but is the only
       way to menus that follow the dark theme. */
    if (set_app_mode) {
        set_app_mode(1);
    }
    icon = LoadImageW(self, MAKEINTRESOURCEW(WIN32_ICON_ID), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED);
    icon_small = LoadImageW(self, MAKEINTRESOURCEW(WIN32_ICON_ID), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                            GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    PostMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)icon);
    PostMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)icon_small);
}

static bool
PlatformInit(void)
{
    WNDCLASSEXW wc;

    Win32ConptyFind();
    QueryPerformanceFrequency(&win32_freq);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = Win32WndProc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_IBEAM);
    wc.lpszClassName = WIN32_CLASS;
    return RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

static void
PlatformQuit(void)
{
    UnregisterClassW(WIN32_CLASS, GetModuleHandleW(NULL));
}

static uint64_t
PlatformTime(void)
{
    LARGE_INTEGER c;
    uint64_t f;

    if (!win32_freq.QuadPart) {
        QueryPerformanceFrequency(&win32_freq);
    }
    QueryPerformanceCounter(&c);
    f = (uint64_t)win32_freq.QuadPart;
    return (uint64_t)c.QuadPart / f * 1000000000u + (uint64_t)c.QuadPart % f * 1000000000u / f;
}

static uint8_t *
PlatformMirrorMap(size_t size, size_t mirrored)
{
    SYSTEM_INFO si;
    HANDLE section;
    uint8_t *base, *lo, *hi;

    GetSystemInfo(&si);
    if (!mirrored || mirrored > size || size % si.dwAllocationGranularity || mirrored % si.dwAllocationGranularity) {
        return NULL;
    }
    section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, (DWORD)((uint64_t)size >> 32),
                                 (DWORD)size, NULL);
    if (!section) {
        return NULL;
    }
    base = VirtualAlloc2(NULL, NULL, size + mirrored, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, NULL, 0);
    if (!base) {
        CloseHandle(section);
        return NULL;
    }
    VirtualFree(base, size, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER);
    lo = MapViewOfFile3(section, GetCurrentProcess(), base, 0, size, MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE, NULL, 0);
    hi = MapViewOfFile3(section, GetCurrentProcess(), base + size, size - mirrored, mirrored, MEM_REPLACE_PLACEHOLDER,
                        PAGE_READWRITE, NULL, 0);
    CloseHandle(section);
    if (!lo || !hi) {
        if (lo) {
            UnmapViewOfFile(lo);
        } else {
            VirtualFree(base, 0, MEM_RELEASE);
        }
        if (hi) {
            UnmapViewOfFile(hi);
        } else {
            VirtualFree(base + size, 0, MEM_RELEASE);
        }
        return NULL;
    }
    return base;
}

static void
PlatformMirrorUnmap(uint8_t *p, size_t size, size_t mirrored)
{
    (void)mirrored;
    UnmapViewOfFile(p);
    UnmapViewOfFile(p + size);
}

static void
Win32FatalBox(void *why)
{
    MessageBoxA(NULL, why, "Velocitty", MB_OK | MB_ICONERROR);
}

/* The box gets a thread of its own, or it would run this one's window. */
static void
PlatformFatal(const char *why)
{
    platform_thread box = { 0 };

    PlatformDiagnosticsReport("%s", why);
    PlatformThreadStart(&box, Win32FatalBox, (void *)why);
    PlatformThreadJoin(&box);
    ExitProcess(1);
}

static uint8_t *
PlatformMemoryReserve(size_t size)
{
    return VirtualAlloc(NULL, size, MEM_RESERVE, PAGE_NOACCESS);
}

static bool
PlatformMemoryCommit(uint8_t *p, size_t size)
{
    return VirtualAlloc(p, size, MEM_COMMIT, PAGE_READWRITE) != NULL;
}

static void
PlatformMemoryDecommit(uint8_t *p, size_t size)
{
    if (size) { /* 0 would mean all of it. */
        VirtualFree(p, size, MEM_DECOMMIT);
    }
}

static void
PlatformMemoryRelease(uint8_t *p, size_t size)
{
    (void)size;
    VirtualFree(p, 0, MEM_RELEASE);
}

static DWORD WINAPI
Win32ThreadMain(LPVOID param)
{
    platform_thread *t = param;

    t->fn(t->arg);
    return 0;
}

static bool
PlatformThreadStart(platform_thread *t, void (*fn)(void *arg), void *arg)
{
    assert(!t->fn);
    *t = (platform_thread){ .fn = fn, .arg = arg };
    t->handle = CreateThread(NULL, 0, Win32ThreadMain, t, 0, NULL);
    if (!t->handle) {
        t->fn = NULL;
    }
    return t->fn != NULL;
}

static void
PlatformThreadJoin(platform_thread *t)
{
    if (t->fn) {
        WaitForSingleObject(t->handle, INFINITE);
        CloseHandle(t->handle);
        *t = (platform_thread){ 0 };
    }
}

static void
PlatformThreadYield(void)
{
    SwitchToThread();
}

static bool
Win32DrivePath(const WCHAR *p)
{
    WCHAR d = p[0] | 0x20;

    return d >= 'a' && d <= 'z' && p[1] == ':' && (p[2] == '\\' || p[2] == '/');
}

static uint8_t *
Win32ReadRegular(arena *a, HANDLE h, bool nofollow, size_t max, size_t *len)
{
    BY_HANDLE_FILE_INFORMATION info;
    DWORD reject = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE | (nofollow ? FILE_ATTRIBUTE_REPARSE_POINT : 0);
    uint64_t size;
    uint8_t *data;
    size_t n = 0, start = a->used, cap = 0;

    if (GetFileType(h) != FILE_TYPE_DISK || !GetFileInformationByHandle(h, &info) || (info.dwFileAttributes & reject)) {
        return NULL;
    }
    size = (uint64_t)info.nFileSizeHigh << 32 | info.nFileSizeLow;
    if (size > max) {
        return NULL;
    }
    data = ArenaTryPush(a, (size_t)size + 1);
    if (!data) {
        return NULL;
    }
    for (;;) {
        DWORD got;

        if (n == cap && !ArenaTryGrow(a, start + MAX(cap * 2, 1))) {
            return NULL;
        }
        cap = a->used - start;
        if (!ReadFile(h, data + n, (DWORD)(cap - n < (1u << 30) ? cap - n : 1u << 30), &got, NULL)) {
            return NULL;
        }
        if (!got) {
            break;
        }
        n += got;
        if (n > max) {
            return NULL;
        }
    }
    *len = n;
    return n ? data : NULL;
}

static HANDLE
Win32OpenRegular(const char *path, DWORD access, DWORD flags)
{
    WCHAR w[WIN32_FILE_PATH];

    if (!Win32Utf8To16(path, w, WIN32_FILE_PATH) || !Win32DrivePath(w)) {
        return INVALID_HANDLE_VALUE;
    }
    return CreateFileW(w, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                       flags | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
}

static uint8_t *
PlatformFileRead(arena *a, const char *path, size_t max, size_t *len)
{
    HANDLE h = Win32OpenRegular(path, GENERIC_READ, 0);
    uint8_t *data;

    if (h == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    data = Win32ReadRegular(a, h, false, max, len);
    CloseHandle(h);
    return data;
}

static uint8_t *
PlatformFileTakeTemp(arena *a, const char *path, const char *marker, size_t max, size_t *len)
{
    WCHAR tmp[MAX_PATH + 1];
    WCHAR w[WIN32_FILE_PATH];
    DWORD tn = GetTempPathW(MAX_PATH + 1, tmp);
    const char *base = path;
    FILE_DISPOSITION_INFO gone = { TRUE };
    size_t wl;
    HANDLE h;
    uint8_t *data;

    for (const char *c = path; *c; c++) {
        base = *c == '/' || *c == '\\' ? c + 1 : base;
    }
    if (!tn || tn > MAX_PATH || !strstr(base, marker) || !Win32Utf8To16(path, w, WIN32_FILE_PATH)) {
        return NULL;
    }
    for (WCHAR *c = w; *c; c++) {
        *c = *c == '/' ? '\\' : *c;
    }
    wl = wcslen(w);
    if (wl <= tn || CompareStringOrdinal(w, (int)tn, tmp, (int)tn, TRUE) != CSTR_EQUAL || wcspbrk(w + tn, L"\\:")) {
        return NULL;
    }
    h = CreateFileW(w, GENERIC_READ | DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                    OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    data = Win32ReadRegular(a, h, true, max, len);
    if (data) {
        SetFileInformationByHandle(h, FileDispositionInfo, &gone, sizeof gone);
    }
    CloseHandle(h);
    return data;
}

/* The bytes go in a file beside the one they replace, for it to be whole at
   any time. Of a link, it is the file it leads to that is replaced. */
static bool
PlatformFileWrite(const char *path, str bytes)
{
    WCHAR to[WIN32_FILE_PATH], from[WIN32_FILE_PATH];
    HANDLE h = Win32OpenRegular(path, FILE_READ_ATTRIBUTES, 0);
    DWORD n;
    bool ok;

    if (h != INVALID_HANDLE_VALUE) {
        n = GetFinalPathNameByHandleW(h, to, WIN32_FILE_PATH, FILE_NAME_NORMALIZED);
        CloseHandle(h);
        if (!n || n >= WIN32_FILE_PATH) {
            return false;
        }
    } else {
        if (!Win32Utf8To16(path, to, WIN32_FILE_PATH) || !Win32DrivePath(to)) {
            return false;
        }
        for (WCHAR *c = to + 3; *c; c++) {
            if (*c == '/' || *c == '\\') {
                *c = 0;
                CreateDirectoryW(to, NULL); /* The file fails if this does. */
                *c = '\\';
            }
        }
    }
    if (swprintf(from, WIN32_FILE_PATH, L"%ls.new", to) < 0) {
        return false;
    }
    h = CreateFileW(from, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    ok = bytes.len <= MAXDWORD && WriteFile(h, bytes.ptr, (DWORD)bytes.len, &n, NULL) && n == bytes.len && FlushFileBuffers(h);
    CloseHandle(h);
    ok = ok && MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) {
        DeleteFileW(from);
    }
    return ok;
}

static bool
PlatformFileExists(const char *path)
{
    HANDLE h = Win32OpenRegular(path, FILE_READ_ATTRIBUTES, 0);
    BY_HANDLE_FILE_INFORMATION info;
    bool ok;

    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    ok = GetFileType(h) == FILE_TYPE_DISK && GetFileInformationByHandle(h, &info) &&
         !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE));
    CloseHandle(h);
    return ok;
}

static uint64_t
PlatformFileStamp(const char *path)
{
    WCHAR w[SPAWN_PATH_MAX];
    WIN32_FILE_ATTRIBUTE_DATA a;
    uint64_t mtime, size;

    if (!Win32Utf8To16(path, w, SPAWN_PATH_MAX) || !GetFileAttributesExW(w, GetFileExInfoStandard, &a)) {
        return 0;
    }
    mtime = ((uint64_t)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime) * 100;
    size = (uint64_t)a.nFileSizeHigh << 32 | a.nFileSizeLow;
    return NumHash(NumHash(0, mtime), size);
}

static int CALLBACK
Win32FontFamilyFound(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM param)
{
    (void)lf;
    (void)tm;
    (void)type;
    *(bool *)param = true;
    return 0;
}

static bool
Win32FontFaceMatches(HDC dc, const WCHAR *name, const WCHAR *actual)
{
    LOGFONTW lf = { 0 };
    bool found = false;

    if (!lstrcmpiW(name, actual)) {
        return true;
    }
    lf.lfCharSet = DEFAULT_CHARSET;
    lstrcpynW(lf.lfFaceName, name, LF_FACESIZE);
    EnumFontFamiliesExW(dc, &lf, Win32FontFamilyFound, (LPARAM)&found, 0);
    return found;
}

static bool
Win32FontCollectionMember(const uint8_t *ttc, size_t ttc_len, const uint8_t *dir, size_t dir_len, uint32_t *index)
{
    uint32_t count;

    if (dir_len < 12 || ttc_len < 12 || memcmp(ttc, "ttcf", 4)) {
        return false;
    }
    count = NumBe32(ttc + 8);
    if (count > (ttc_len - 12) / 4) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t off = NumBe32(ttc + 12 + (size_t)i * 4);

        if (off <= ttc_len && dir_len <= ttc_len - off && !memcmp(ttc + off, dir, dir_len)) {
            *index = i;
            return true;
        }
    }
    return false;
}

/* What GetFontRealizationInfo and GetFontFileInfo fill in. No header has them. */
typedef struct win32_font_info {
    DWORD size;
    DWORD flags;
    DWORD cache;
    DWORD instance;
    DWORD files;
    WORD  face;
    WORD  simulations;
} win32_font_info;

typedef struct win32_font_file {
    FILETIME       written;
    LARGE_INTEGER  size;
    WCHAR          path[MAX_PATH * 2];
    const uint8_t *data;
} win32_font_file;

typedef BOOL(WINAPI *win32_get_font_info)(HDC dc, win32_font_info *info);
typedef BOOL(WINAPI *win32_get_font_file)(DWORD instance, DWORD index, void *file, SIZE_T len, SIZE_T *need);

/* Map the file of the font in dc, so that all windows share its pages. It stays
   mapped until the process ends: another type_context may want it again. */
static const uint8_t *
Win32FontMap(HDC dc, size_t max, size_t *len)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    static win32_font_file files[WIN32_FONT_FILES];
    static size_t files_len;
    HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
    win32_get_font_info get_info = (win32_get_font_info)(void *)GetProcAddress(gdi, "GetFontRealizationInfo");
    win32_get_font_file get_file = (win32_get_font_file)(void *)GetProcAddress(gdi, "GetFontFileInfo");
    win32_font_info info = { .size = sizeof info };
    win32_font_file f = { 0 };
    HANDLE file, map;
    SIZE_T need;

    if (!get_info || !get_file || !get_info(dc, &info) || info.files != 1 ||
        !get_file(info.instance, 0, &f, offsetof(win32_font_file, data), &need) || f.size.QuadPart <= 0 ||
        (uint64_t)f.size.QuadPart > max) {
        return NULL;
    }
    AcquireSRWLockExclusive(&lock);
    for (size_t i = 0; i < files_len && !f.data; i++) {
        if (!lstrcmpiW(files[i].path, f.path) && files[i].size.QuadPart == f.size.QuadPart) {
            f.data = files[i].data;
        }
    }
    if (!f.data) {
        file = CreateFileW(f.path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            /* The whole file: its size may no longer be what GDI saw. */
            if (GetFileSizeEx(file, &f.size) && f.size.QuadPart > 0 && (uint64_t)f.size.QuadPart <= max &&
                (map = CreateFileMappingW(file, NULL, PAGE_READONLY, 0, 0, NULL))) {
                f.data = MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
                CloseHandle(map);
            }
            CloseHandle(file);
        }
        if (f.data && files_len < WIN32_FONT_FILES) {
            files[files_len++] = f;
        }
    }
    ReleaseSRWLockExclusive(&lock);
    *len = f.data ? (size_t)f.size.QuadPart : 0;
    return f.data;
}

static const uint8_t *
Win32FontData(HDC dc, size_t max, size_t *len, uint32_t *index)
{
    const uint8_t *data = Win32FontMap(dc, max, len);
    uint8_t dir[12 + 16 * WIN32_FONT_TABLES];
    DWORD dir_len;

    if (!data || *len < 12 || memcmp(data, "ttcf", 4)) {
        return data;
    }
    if (GetFontData(dc, 0, 0, dir, 12) != 12) {
        return NULL;
    }
    dir_len = 12 + 16 * ((DWORD)dir[4] << 8 | dir[5]);
    if (dir_len > sizeof dir || GetFontData(dc, 0, 0, dir, dir_len) != dir_len ||
        !Win32FontCollectionMember(data, *len, dir, dir_len, index)) {
        return NULL;
    }
    return data;
}

static const uint8_t *
PlatformFontLoad(arena *a, const char *family, bool bold, bool italic, bool exact, size_t max, size_t *len, uint32_t *index)
{
    WCHAR name[LF_FACESIZE], actual[LF_FACESIZE];
    const uint8_t *data = NULL;
    HFONT font;
    HGDIOBJ old;
    HDC dc;

    (void)a;
    *index = 0;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, family ? family : "Consolas", -1, name, LF_FACESIZE)) {
        return NULL;
    }
    dc = CreateCompatibleDC(NULL);
    if (!dc) {
        return NULL;
    }
    font = CreateFontW(16, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, italic, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS,
                       CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, FIXED_PITCH | FF_MODERN, name);
    if (!font) {
        DeleteDC(dc);
        return NULL;
    }
    old = SelectObject(dc, font);
    if (!exact || (GetTextFaceW(dc, LF_FACESIZE, actual) && Win32FontFaceMatches(dc, name, actual))) {
        data = Win32FontData(dc, max, len, index);
    }
    SelectObject(dc, old);
    DeleteObject(font);
    DeleteDC(dc);
    return data;
}

static bool
PlatformEnvUserPath(char *buf, size_t cap, const char *xdg, str home_rel, str rel, str *out)
{
    char base[SPAWN_PATH_MAX];
    str b;
    int n;

    if (PlatformEnvGet(xdg, base, sizeof base, &b)) {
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

static bool
Win32StderrIsConsole(void)
{
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    DWORD mode;

    return h && h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode);
}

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
    if (platform_diag_visible > 0 || (platform_diag_visible < 0 && Win32StderrIsConsole())) {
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
    return (int)GetCurrentProcessId();
}

static int
PlatformEnvSet(const char *name, const char *value)
{
    WCHAR k[256];
    WCHAR *v = NULL;
    arena scratch = { 0 };
    bool ok = true;

    if (!Win32Utf8To16(name, k, 256)) {
        return -1;
    }
    if (value) {
        int n = MultiByteToWideChar(CP_UTF8, 0, value, -1, NULL, 0);

        v = ArenaPush(&scratch, (size_t)n * sizeof *v);
        ok = MultiByteToWideChar(CP_UTF8, 0, value, -1, v, n);
    }
    ok = ok && SetEnvironmentVariableW(k, v);
    ArenaRelease(&scratch);
    return ok ? 0 : -1;
}

static bool
PlatformEnvGet(const char *key, char *buf, size_t cap, str *out)
{
    WCHAR k[256];
    WCHAR v[SPAWN_PATH_MAX];
    DWORD n;
    int len;

    if (!Win32Utf8To16(key, k, 256)) {
        return false;
    }
    n = GetEnvironmentVariableW(k, v, SPAWN_PATH_MAX);
    if (!n || n >= SPAWN_PATH_MAX) {
        return false;
    }
    len = Win32Utf16To8(v, (int)n, buf, cap);
    if (!len || (size_t)len >= cap) {
        return false;
    }
    buf[len] = 0;
    *out = (str){ buf, (size_t)len };
    return true;
}

static int
PlatformCwd(char *buf, size_t cap)
{
    WCHAR w[SPAWN_PATH_MAX];
    DWORD n = GetCurrentDirectoryW(SPAWN_PATH_MAX, w);
    int len;

    if (!n || n >= SPAWN_PATH_MAX) {
        return -1;
    }
    len = Win32Utf16To8(w, (int)n, buf, cap);
    if (!len || (size_t)len >= cap) {
        return -1;
    }
    buf[len] = 0;
    return len;
}

static int
PlatformChdir(const char *path)
{
    WCHAR w[SPAWN_PATH_MAX];

    if (!Win32Utf8To16(path, w, SPAWN_PATH_MAX)) {
        return -1;
    }
    return SetCurrentDirectoryW(w) ? 0 : -1;
}

static int
PlatformWindowOpen(window *w, const char *title, const char *class_name, uint32_t width, uint32_t height)
{
    win32_window *ww;
    WCHAR name[1024];

    assert(w->tabs); /* The window procedure goes by it from the first message. */
    (void)class_name;
    *w = (window){ .tabs = w->tabs, .memory.size = WINDOW_RESERVE };
    ww = ArenaPush(&w->memory, sizeof *ww);
    w->paste.memory = ArenaSplit(&w->memory, WINDOW_PASTE_RESERVE);
    ww->blended = ArenaSplit(&w->memory, WINDOW_FB_RESERVE);
    ww->owner = w;
    ww->alpha = 255;
    ww->cursor = LoadCursorW(NULL, (LPCWSTR)IDC_IBEAM);
    w->native = ww;
    if (!Win32Utf8To16(title, name, 1024)) {
        name[0] = 0;
    }
    if (!CreateWindowExW(0, WIN32_CLASS, name, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, (int)width, (int)height, NULL, NULL,
                         GetModuleHandleW(NULL), ww)) {
        Win32UiFree(&ww->ui);
        ArenaRelease(&w->memory);
        memset(w, 0, sizeof *w);
        return -1;
    }
    ww->hdc = GetDC(ww->hwnd);
    Win32FrameTheme(ww);
    AppendMenuW(GetSystemMenu(ww->hwnd, FALSE), MF_SEPARATOR, 0, NULL);
    AppendMenuW(GetSystemMenu(ww->hwnd, FALSE), MF_STRING, FRAME_SC_SETTINGS, L"Settings\tCtrl+,");
    return 0;
}

/* Give the terminal width x height pixels, below the tab strip. */
static int
PlatformWindowFit(window *w, uint32_t width, uint32_t height)
{
    win32_window *ww = w->native;
    RECT r = { 0, 0, (LONG)width, (LONG)height };

    /* The scale is that of the monitor Windows chose. */
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW & ~(DWORD)WS_CAPTION, FALSE, 0, GetDpiForWindow(ww->hwnd));
    SetWindowPos(ww->hwnd, NULL, 0, 0, r.right - r.left, r.bottom + TabsHeight(ww->owner),
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return w->fb.width ? 0 : -1;
}

/* Present what is drawn already, once, and only if it still fits: the window
   may come up maximized. */
static void
Win32PresentFirst(win32_window *ww)
{
    RECT r;

    if (ww->shown && !ww->presented && ww->owner->picture.pixels && GetClientRect(ww->hwnd, &r) && (uint32_t)r.right == ww->owner->fb.width &&
        (uint32_t)(r.bottom - TabsHeight(ww->owner)) == ww->owner->fb.height) {
        PlatformWindowPresent(ww->owner);
        ww->presented = true;
        ww->shown(ww->shown_ctx);
        PlatformThreadStart(&ww->late, Win32Late, ww->hwnd);
    }
}

static void
PlatformWindowShow(window *w, void (*shown)(void *ctx), void *ctx)
{
    win32_window *ww = w->native;

    assert(shown);
    ww->shown = shown;
    ww->shown_ctx = ctx;
    ShowWindow(ww->hwnd, SW_SHOWNORMAL);
    if (!ww->presented) { /* It was not activated. */
        TabsDraw(w);
        Win32PresentFirst(ww);
    }
    if (!ww->presented) { /* It came up in another size: the next frame will do. */
        ww->presented = true;
        shown(ctx);
        PlatformThreadStart(&ww->late, Win32Late, ww->hwnd);
    }
}

static void
PlatformWindowClose(window *w)
{
    win32_window *ww = w->native;

    if (ww) {
        PlatformThreadJoin(&ww->late);
        Win32SettingsClose(&ww->settings);
        Win32UiFree(&ww->ui);
        if (ww->hdc) {
            ReleaseDC(ww->hwnd, ww->hdc);
        }
        SetWindowLongPtrW(ww->hwnd, GWLP_USERDATA, 0);
        DestroyWindow(ww->hwnd);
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
    win32_window *ww = w ? w->native : NULL;
    UINT dpi = ww ? GetDpiForWindow(ww->hwnd) : GetDpiForSystem();

    return dpi ? (float)dpi / 96.0f : 1.0f;
}

static uint32_t
PlatformWindowRefreshRate(window *w)
{
    win32_window *ww = w->native;
    MONITORINFOEXW mi;
    DEVMODEW dm;

    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    memset(&dm, 0, sizeof dm);
    dm.dmSize = sizeof dm;
    assert(ww);
    if (GetMonitorInfoW(MonitorFromWindow(ww->hwnd, MONITOR_DEFAULTTONEAREST), (MONITORINFO *)&mi) &&
        EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1) {
        return dm.dmDisplayFrequency;
    }
    return 60;
}

static void
Win32Present(win32_window *ww, const uint32_t *pixels, int x, int y, uint32_t width, uint32_t height, uint32_t stride)
{
    BITMAPINFO bmi;

    memset(&bmi, 0, sizeof bmi);
    bmi.bmiHeader.biSize = sizeof bmi.bmiHeader;
    bmi.bmiHeader.biWidth = (LONG)stride;
    bmi.bmiHeader.biHeight = -(LONG)height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    SetDIBitsToDevice(ww->hdc, x, y, width, height, 0, 0, 0, height, pixels, &bmi, DIB_RGB_COLORS);
}

/* Blended a few rows at a time, to stay in the cache. */
#define WIN32_BLEND_ROWS 32

/* DWM takes premultiplied pixels. Those of the background colour get its alpha,
   all others stay solid. */
static void
Win32Blend(uint32_t *dst, const uint32_t *src, size_t n, uint32_t key, uint8_t alpha)
{
    uint32_t back = (uint32_t)alpha << 24 | ((key >> 16 & 0xFF) * alpha + 127) / 255 << 16 |
                    ((key >> 8 & 0xFF) * alpha + 127) / 255 << 8 | ((key & 0xFF) * alpha + 127) / 255;
    size_t i = 0;

    for (; i + 8 <= n; i += 8) {
        simd_u32x8 v, hit;

        memcpy(&v, src + i, sizeof v);
        hit = (simd_u32x8)((v & 0xFFFFFF) == key);
        v = (hit & back) | (~hit & (v | 0xFF000000u));
        memcpy(dst + i, &v, sizeof v);
    }
    for (; i < n; i++) {
        dst[i] = (src[i] & 0xFFFFFF) == key ? back : src[i] | 0xFF000000u;
    }
}

static void
PlatformWindowPresentRect(window *w, uint32_t y, uint32_t h)
{
    win32_window *ww = w->native;
    const picture *p = &w->picture;
    uint32_t top = MAX(y, p->y), end = MIN(y + h, p->y + p->h);
    const uint32_t *pixels;
    uint32_t *blended;

    assert(ww);
    if (!p->pixels || !p->w || top >= end) {
        return;
    }
    pixels = p->pixels + (size_t)(top - p->y) * p->stride;
    h = end - top;
    top += (uint32_t)TabsHeight(w);
    if (ww->alpha == 255) {
        Win32Present(ww, pixels, (int)p->x, (int)top, p->w, h, p->stride);
        return;
    }
    ArenaGrow(&ww->blended, (size_t)p->stride * WIN32_BLEND_ROWS * sizeof *pixels);
    blended = (uint32_t *)ww->blended.base;
    for (uint32_t done = 0; done < h; done += WIN32_BLEND_ROWS) {
        uint32_t rows = MIN(h - done, WIN32_BLEND_ROWS);

        Win32Blend(blended, pixels + (size_t)done * p->stride, (size_t)rows * p->stride, ww->key, ww->alpha);
        Win32Present(ww, blended, (int)p->x, (int)(top + done), p->w, rows, p->stride);
    }
}

/* GDI's brushes have no alpha, but a stretched pixel does. */
static void
Win32PresentBack(win32_window *ww, uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
    BITMAPINFO bmi = { .bmiHeader = { sizeof bmi.bmiHeader, 1, 1, 1, 32, BI_RGB, 0, 0, 0, 0, 0 } };
    uint32_t back = ww->owner->picture.back;

    if (ww->alpha != 255) {
        Win32Blend(&back, &ww->owner->picture.back, 1, ww->key, ww->alpha);
    }
    if (width && height) {
        StretchDIBits(ww->hdc, (int)x, (int)y + TabsHeight(ww->owner), (int)width, (int)height, 0, 0, 1, 1, &back, &bmi,
                      DIB_RGB_COLORS, SRCCOPY);
    }
}

static void
PlatformWindowPresent(window *w)
{
    win32_window *ww = w->native;
    const picture *p = &w->picture;
    uint32_t right = p->x + p->w, bottom = p->y + p->h;

    if (!p->pixels) {
        return;
    }
    assert(right <= w->fb.width && bottom <= w->fb.height);
    Win32PresentBack(ww, 0, 0, w->fb.width, p->y);
    Win32PresentBack(ww, 0, p->y, p->x, p->h);
    Win32PresentBack(ww, right, p->y, w->fb.width - right, p->h);
    Win32PresentBack(ww, 0, bottom, w->fb.width, w->fb.height - bottom);
    PlatformWindowPresentRect(w, p->y, p->h);
}

static void
PlatformWindowSetTitle(window *w, const char *title)
{
    win32_window *ww = w->native;
    WCHAR name[1024];

    assert(ww);
    if (Win32Utf8To16(title, name, 1024)) {
        SetWindowTextW(ww->hwnd, name);
    }
}

static void
Win32ImeApply(win32_window *ww)
{
    HIMC imc;
    COMPOSITIONFORM cf;
    CANDIDATEFORM df;
    RECT at = ww->ime;

    if (!ww->ime_set || !(imc = ImmGetContext(ww->hwnd))) {
        return;
    }
    OffsetRect(&at, 0, TabsHeight(ww->owner));
    memset(&cf, 0, sizeof cf);
    cf.dwStyle = CFS_POINT;
    cf.ptCurrentPos.x = ww->ime.left;
    cf.ptCurrentPos.y = at.top;
    ImmSetCompositionWindow(imc, &cf);
    memset(&df, 0, sizeof df);
    df.dwStyle = CFS_EXCLUDE;
    df.ptCurrentPos.x = ww->ime.left;
    df.ptCurrentPos.y = at.bottom;
    df.rcArea = at;
    ImmSetCandidateWindow(imc, &df);
    ImmReleaseContext(ww->hwnd, imc);
}

static void
PlatformWindowSetTextInputRect(window *w, int32_t x, int32_t y, int32_t width, int32_t height)
{
    win32_window *ww = w->native;

    assert(ww);
    ww->ime = (RECT){ x, y, x + width, y + height };
    ww->ime_set = true;
    Win32ImeApply(ww);
}

static void
PlatformWindowSetOpacity(window *w, uint8_t alpha, uint32_t bg)
{
    win32_window *ww = w->native;
    /* An empty blur region blurs nothing, but makes DWM honour the alpha. */
    DWM_BLURBEHIND blur = { .dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION, .fEnable = alpha != 255 };

    assert(ww);
    ww->alpha = alpha;
    ww->key = bg;
    blur.hRgnBlur = CreateRectRgn(0, 0, -1, -1);
    DwmEnableBlurBehindWindow(ww->hwnd, &blur);
    DeleteObject(blur.hRgnBlur);
    RedrawWindow(ww->hwnd, NULL, NULL, RDW_INVALIDATE | RDW_FRAME);
}

static void
PlatformWindowSetPointer(window *w, cursor_shape shape)
{
    static const LPCWSTR ids[] = {
        [CURSOR_SHAPE_DEFAULT] = (LPCWSTR)IDC_IBEAM,   [CURSOR_SHAPE_TEXT] = (LPCWSTR)IDC_IBEAM,
        [CURSOR_SHAPE_HAND] = (LPCWSTR)IDC_HAND,       [CURSOR_SHAPE_WAIT] = (LPCWSTR)IDC_WAIT,
        [CURSOR_SHAPE_CROSSHAIR] = (LPCWSTR)IDC_CROSS, [CURSOR_SHAPE_NOT_ALLOWED] = (LPCWSTR)IDC_NO,
        [CURSOR_SHAPE_HELP] = (LPCWSTR)IDC_HELP,
    };
    win32_window *ww = w->native;
    POINT pt;
    RECT r;

    assert(ww);
    assert((unsigned)shape < sizeof ids / sizeof ids[0]);
    ww->cursor = LoadCursorW(NULL, ids[shape]);
    if (GetCursorPos(&pt) && ScreenToClient(ww->hwnd, &pt) && GetClientRect(ww->hwnd, &r) && PtInRect(&r, pt) &&
        pt.y >= TabsHeight(ww->owner)) {
        SetCursor(ww->cursor);
    }
}

static void
PlatformWindowSetClipboard(window *w, str text)
{
    win32_window *ww = w->native;
    int n = text.len ? MultiByteToWideChar(CP_UTF8, 0, text.ptr, (int)text.len, NULL, 0) : 0;
    HGLOBAL mem;
    WCHAR *dst;

    assert(ww);
    if (n < 0 || text.len > INT_MAX || !(mem = GlobalAlloc(GMEM_MOVEABLE, ((size_t)n + 1) * sizeof(WCHAR)))) {
        return;
    }
    dst = GlobalLock(mem);
    if (n) {
        MultiByteToWideChar(CP_UTF8, 0, text.ptr, (int)text.len, dst, n);
    }
    dst[n] = 0;
    GlobalUnlock(mem);
    if (!OpenClipboard(ww->hwnd)) {
        GlobalFree(mem);
        return;
    }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, mem)) {
        GlobalFree(mem);
    }
    CloseClipboard();
}

static bool
Win32AppendText(str_buf *out, const WCHAR *s)
{
    size_t len = wcslen(s);
    int n = Win32Utf16To8(s, (int)len, NULL, 0);

    if (!len) {
        return true;
    }
    if (len > INT_MAX / 3 || !n || !StrBufReserve(out, (size_t)n)) {
        return false;
    }
    out->len += (size_t)Win32Utf16To8(s, (int)len, (char *)out->memory.base + out->len, (size_t)n);
    return true;
}

/* A path as a shell word, after a space if it is not the first. */
static bool
Win32AppendPath(str_buf *out, const WCHAR *path)
{
    bool quote = wcspbrk(path, L" &()^;,'`%$@{}[]+=!~") != NULL;

    return (!out->len || StrBufAppend(out, STR(" "))) && (!quote || StrBufAppend(out, STR("\""))) &&
           Win32AppendText(out, path) && (!quote || StrBufAppend(out, STR("\"")));
}

/* Write bitmap to a new PNG in the temporary folder. */
static bool
Win32SaveBitmap(HBITMAP bitmap, WCHAR path[WIN32_FILE_PATH])
{
    static const GUID png = { 0x557CF406, 0x1A04, 0x11D3, { 0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E } };
    win32_gdiplus_input input = { .version = 1 };
    HMODULE lib = LoadLibraryExW(L"gdiplus.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    WCHAR dir[MAX_PATH + 1];
    ULONG_PTR token;
    SYSTEMTIME t;
    void *image = NULL;
    bool ok = false;

    if (!lib) {
        return false;
    }
#define X(name, args) int(WINAPI *name) args = (int(WINAPI *) args)(void *)GetProcAddress(lib, #name);
    WIN32_GDIPLUS_API(X)
#undef X
    GetLocalTime(&t);
    if (GdiplusStartup && GdipCreateBitmapFromHBITMAP && GdipSaveImageToFile && GdipDisposeImage && GdiplusShutdown &&
        GetTempPathW(MAX_PATH + 1, dir) && !GdiplusStartup(&token, &input, NULL)) {
        swprintf(path, WIN32_FILE_PATH, L"%lsvelocitty-%04d%02d%02d-%02d%02d%02d-%03d.png", dir, t.wYear, t.wMonth, t.wDay,
                 t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
        if (!GdipCreateBitmapFromHBITMAP(bitmap, NULL, &image)) {
            ok = !GdipSaveImageToFile(image, path, &png, NULL);
            GdipDisposeImage(image);
        }
        GdiplusShutdown(token);
    }
    FreeLibrary(lib);
    return ok;
}

/* The open clipboard as text: its text, else the paths of its files, else
   the path of a PNG of its image. Programs in the terminal can only be sent
   text, and take an image by its path. */
static bool
Win32ClipboardText(str_buf *out)
{
    WCHAR path[WIN32_FILE_PATH];
    const WCHAR *text;
    HANDLE mem;
    bool ok = true;

    if ((mem = GetClipboardData(CF_UNICODETEXT))) {
        text = GlobalLock(mem);
        ok = text && Win32AppendText(out, text);
        GlobalUnlock(mem);
        return ok;
    }
    if ((mem = GetClipboardData(CF_HDROP))) {
        UINT count = DragQueryFileW(mem, UINT_MAX, NULL, 0);

        for (UINT i = 0; i < count && ok; i++) {
            ok = DragQueryFileW(mem, i, path, WIN32_FILE_PATH) && Win32AppendPath(out, path);
        }
        return ok;
    }
    mem = GetClipboardData(CF_BITMAP);
    return mem && Win32SaveBitmap(mem, path) && Win32AppendPath(out, path);
}

static void
PlatformWindowRequestPaste(window *w, clipboard from)
{
    win32_window *ww = w->native;
    bool ok;

    assert(ww);
    if (from != CLIPBOARD_CLIPBOARD || !OpenClipboard(ww->hwnd)) {
        return;
    }
    StrBufClear(&w->paste);
    ok = Win32ClipboardText(&w->paste);
    CloseClipboard();
    if (ok && w->paste.len) {
        Win32PushPaste(ww);
    }
}

static bool
PlatformDesktopCanOpen(str uri)
{
    return StrStartsWith(uri, STR("https://")) || StrStartsWith(uri, STR("http://")) || StrStartsWith(uri, STR("mailto:"));
}

static void
PlatformDesktopOpenLink(str uri)
{
    WCHAR wide[URI_MAX_LEN + 1];
    int n;

    if (!PlatformDesktopCanOpen(uri) || uri.len > URI_MAX_LEN || memchr(uri.ptr, 0, uri.len)) {
        return;
    }
    n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, uri.ptr, (int)uri.len, wide, URI_MAX_LEN);
    if (n <= 0) {
        return;
    }
    wide[n] = 0;
    ShellExecuteW(NULL, L"open", wide, NULL, NULL, SW_SHOWNORMAL);
}

static bool
PlatformWindowPollEvent(window *w, event *ev)
{
    win32_window *ww = w->native;
    MSG msg;

    assert(ww);
    while (!ww->len && PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            memset(ev, 0, sizeof *ev);
            ev->kind = EVENT_QUIT;
            return true;
        }
        if (ww->settings.hwnd && IsDialogMessageW(ww->settings.hwnd, &msg)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (!ww->len) {
        return false;
    }
    *ev = ww->queue[ww->head];
    ww->head = (ww->head + 1) % WIN32_QUEUE;
    ww->len--;
    return true;
}

/* ours never waits, unlike either end of CreatePipe. The console has theirs. */
static bool
Win32Pipe(HANDLE *ours, HANDLE *theirs, bool input)
{
    static LONG serial;
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    WCHAR name[96];

    swprintf(name, 96, L"\\\\.\\pipe\\velocitty-%lu-%ld", GetCurrentProcessId(), InterlockedIncrement(&serial));
    *ours = CreateNamedPipeW(name, (input ? PIPE_ACCESS_OUTBOUND : PIPE_ACCESS_INBOUND) | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                             PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                             input ? WIN32_INPUT_BUFFER : 0, input ? 0 : WIN32_PIPE_BUFFER, 0, NULL);
    if (*ours == INVALID_HANDLE_VALUE) {
        *ours = NULL;
        return false;
    }
    *theirs = CreateFileW(name, input ? GENERIC_READ : GENERIC_WRITE, 0, &sa, OPEN_EXISTING, 0, NULL);
    if (*theirs == INVALID_HANDLE_VALUE) {
        *theirs = NULL;
        CloseHandle(*ours);
        *ours = NULL;
        return false;
    }
    return true;
}

static DWORD WINAPI
Win32PtyCloser(LPVOID arg)
{
    win32_pty *t = arg;

    win32_ClosePseudoConsole(t->pc);
    return 0;
}

static void
Win32PtyReap(win32_pty *t)
{
    if (t->closing || WaitForSingleObject(t->proc, 0) != WAIT_OBJECT_0) {
        return;
    }
    t->closing = true;
    t->closer = CreateThread(NULL, 0, Win32PtyCloser, t, 0, NULL);
    if (!t->closer) {
        win32_ClosePseudoConsole(t->pc);
    }
}

static bool
Win32QuoteArg(WCHAR *out, size_t cap, size_t *n, const char *arg)
{
    WCHAR w[SPAWN_PATH_MAX];
    bool quote;
    size_t slashes = 0;

    if (!Win32Utf8To16(arg, w, SPAWN_PATH_MAX)) {
        return false;
    }
    quote = !w[0] || wcspbrk(w, L" \t\"") != NULL;
    if (*n && *n < cap) {
        out[(*n)++] = L' ';
    }
    if (quote && *n < cap) {
        out[(*n)++] = L'"';
    }
    for (WCHAR *c = w; *c; c++) {
        if (*c == L'\\') {
            slashes++;
        } else {
            if (*c == L'"') {
                for (size_t i = 0; i < slashes + 1 && *n < cap; i++) {
                    out[(*n)++] = L'\\';
                }
            }
            slashes = 0;
        }
        if (*n < cap) {
            out[(*n)++] = *c;
        }
    }
    if (quote) {
        for (size_t i = 0; i < slashes && *n < cap; i++) {
            out[(*n)++] = L'\\';
        }
        if (*n < cap) {
            out[(*n)++] = L'"';
        }
    }
    return *n < cap;
}

static int
PlatformPtyOpen(pty *p, dimensions dims, spawn_options spawn)
{
    static WCHAR cmd[WIN32_CMDLINE];
    WCHAR cwd[SPAWN_PATH_MAX];
    char shell[SPAWN_PATH_MAX];
    const char *fallback[2] = { shell, NULL };
    const char *const *argv = spawn.argv;
    HANDLE in_r = NULL, out_w = NULL;
    STARTUPINFOEXW si;
    PROCESS_INFORMATION pi;
    SIZE_T attr_n = 0;
    COORD size = { (SHORT)(dims.cols ? dims.cols : 80), (SHORT)(dims.rows ? dims.rows : 24) };
    win32_pty *t;
    size_t n = 0;
    str sh;

    assert(!p->native); /* Its threads use the memory. */
    *p = (pty){ .memory = p->memory, .fd = PLATFORM_HANDLE_INVALID };
    ArenaRewind(&p->memory, 0);
    Win32ConptyLoad();
    if (!argv || !argv[0]) {
        if (!PlatformEnvGet("COMSPEC", shell, sizeof shell, &sh)) {
            strcpy(shell, "cmd.exe");
        }
        argv = fallback;
    }
    for (size_t i = 0; argv[i]; i++) {
        if (!Win32QuoteArg(cmd, WIN32_CMDLINE - 1, &n, argv[i])) {
            return -1;
        }
    }
    cmd[n] = 0;
    if (spawn.cwd && !Win32Utf8To16(spawn.cwd, cwd, SPAWN_PATH_MAX)) {
        return -1;
    }
    if (spawn.term) {
        PlatformEnvSet("TERM", spawn.term);
    }
    if (spawn.program) {
        PlatformEnvSet("TERM_PROGRAM", spawn.program);
    }
    t = ArenaPush(&p->memory, sizeof *t);
    t->wbuf = ArenaPush(&p->memory, WIN32_WRITE_RING);
    t->rbuf = ArenaPush(&p->memory, WIN32_READ_AHEAD);
    t->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    t->timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    t->rdone = CreateEventW(NULL, TRUE, FALSE, NULL);
    t->wdone = CreateEventW(NULL, TRUE, FALSE, NULL);
    t->ahead.hEvent = t->ready;
    t->rov.hEvent = t->rdone;
    t->wov.hEvent = t->wdone;
    if (!t->ready || !t->timer || !t->rdone || !t->wdone || !Win32Pipe(&t->in_w, &in_r, true) ||
        !Win32Pipe(&t->out_r, &out_w, false) ||
        win32_CreatePseudoConsole(size, in_r, out_w, 0, &t->pc) != S_OK) {
        goto fail;
    }
    CloseHandle(in_r);
    CloseHandle(out_w);
    in_r = out_w = NULL;
    memset(&si, 0, sizeof si);
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = INVALID_HANDLE_VALUE;
    si.StartupInfo.hStdOutput = INVALID_HANDLE_VALUE;
    si.StartupInfo.hStdError = INVALID_HANDLE_VALUE;
    InitializeProcThreadAttributeList(NULL, 1, 0, &attr_n);
    si.lpAttributeList = ArenaPush(&p->memory, attr_n);
    if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attr_n)) {
        goto fail;
    }
    if (!UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, t->pc, sizeof t->pc, NULL, NULL) ||
        !CreateProcessW(NULL, cmd, NULL, NULL, FALSE, EXTENDED_STARTUPINFO_PRESENT, NULL, spawn.cwd ? cwd : NULL,
                        &si.StartupInfo, &pi)) {
        DeleteProcThreadAttributeList(si.lpAttributeList);
        goto fail;
    }
    DeleteProcThreadAttributeList(si.lpAttributeList);
    CloseHandle(pi.hThread);
    t->proc = pi.hProcess;
    p->native = t;
    p->fd = t->ready;
    p->pid = (int)pi.dwProcessId;
    return 0;

fail:
    if (in_r) {
        CloseHandle(in_r);
    }
    if (out_w) {
        CloseHandle(out_w);
    }
    if (t->pc) {
        win32_ClosePseudoConsole(t->pc);
    }
    if (t->in_w) {
        CloseHandle(t->in_w);
    }
    if (t->out_r) {
        CloseHandle(t->out_r);
    }
    if (t->ready) {
        CloseHandle(t->ready);
    }
    if (t->timer) {
        CloseHandle(t->timer);
    }
    if (t->rdone) {
        CloseHandle(t->rdone);
    }
    if (t->wdone) {
        CloseHandle(t->wdone);
    }
    return -1;
}

static void
PlatformPtyClose(pty *p)
{
    win32_pty *t = p->native;

    if (!t) {
        return;
    }
    if (WaitForSingleObject(t->proc, 0) == WAIT_TIMEOUT) {
        TerminateProcess(t->proc, 0);
    }
    if (t->writing) {
        DWORD put;

        CancelIoEx(t->in_w, &t->wov);
        GetOverlappedResult(t->in_w, &t->wov, &put, TRUE);
    }
    if (t->reading) {
        DWORD got;

        CancelIoEx(t->out_r, &t->ahead);
        GetOverlappedResult(t->out_r, &t->ahead, &got, TRUE);
    }
    CloseHandle(t->out_r);
    if (!t->closing) {
        t->closing = true;
        t->closer = CreateThread(NULL, 0, Win32PtyCloser, t, 0, NULL);
        if (!t->closer) {
            win32_ClosePseudoConsole(t->pc);
        }
    }
    if (t->closer) {
        WaitForSingleObject(t->closer, INFINITE);
        CloseHandle(t->closer);
    }
    CloseHandle(t->in_w);
    CloseHandle(t->proc);
    CloseHandle(t->ready);
    CloseHandle(t->timer);
    CloseHandle(t->rdone);
    CloseHandle(t->wdone);
    p->native = NULL;
    p->fd = PLATFORM_HANDLE_INVALID;
    p->pid = 0;
}

static platform_handle
PlatformPtyFd(const pty *p)
{
    return p->fd;
}

/* Write what is in the ring. Small pieces go right into the pipe's buffer. If
   wait, take the time to get at least one piece there. */
static void
Win32PtySend(win32_pty *t, bool wait)
{
    while (!t->wclosed) {
        DWORD n = 0;

        if (t->writing) {
            if (!GetOverlappedResult(t->in_w, &t->wov, &n, wait)) {
                if (GetLastError() == ERROR_IO_INCOMPLETE) {
                    return;
                }
                n = 0;
            }
            t->writing = false;
            if (!n) {
                break;
            }
            assert(n <= t->wlen);
            t->whead = (t->whead + n) % WIN32_WRITE_RING;
            t->wlen -= n;
            wait = false;
        }
        if (!t->wlen) {
            return;
        }
        n = (DWORD)MIN(t->wlen, WIN32_WRITE_RING - t->whead);
        t->writing = WriteFile(t->in_w, t->wbuf + t->whead, n, NULL, &t->wov) || GetLastError() == ERROR_IO_PENDING;
        if (!t->writing) {
            break;
        }
    }
    t->wclosed = true;
    t->wlen = 0;
}

static void
PlatformPtyWrite(pty *p, str bytes)
{
    win32_pty *t = p->native;

    if (!t) {
        return;
    }
    t->streaming = false; /* Whoever gets this may answer at once. */
    while (bytes.len && !t->wclosed) {
        size_t tail = (t->whead + t->wlen) % WIN32_WRITE_RING;
        size_t n = MIN(WIN32_WRITE_RING - t->wlen, WIN32_WRITE_RING - tail);

        n = MIN(n, bytes.len);
        memcpy(t->wbuf + tail, bytes.ptr, n);
        t->wlen += n;
        bytes.ptr += n;
        bytes.len -= n;
        Win32PtySend(t, !n);
    }
}

static void
PlatformPtyFlush(pty *p)
{
    if (p->native) {
        Win32PtySend(p->native, false);
    }
}

static void
PlatformPtySetWinsize(pty *p, dimensions dims)
{
    win32_pty *t = p->native;
    COORD size = { (SHORT)(dims.cols ? dims.cols : 80), (SHORT)(dims.rows ? dims.rows : 24) };

    if (t && !t->closing) {
        win32_ResizePseudoConsole(t->pc, size);
    }
}

static bool
Win32PtyAvailable(win32_pty *t, DWORD *avail)
{
    DWORD got = 0;

    if (t->reading && HasOverlappedIoCompleted(&t->ahead)) {
        t->reading = false;
        if (!GetOverlappedResult(t->out_r, &t->ahead, &got, FALSE)) {
            t->eof = true;
        }
        t->roff = 0;
        t->rlen = got;
    }
    *avail = (DWORD)(t->rlen - t->roff);
    /* What comes while a read is under way goes there. */
    if (!*avail && !t->reading && !t->eof && !PeekNamedPipe(t->out_r, NULL, 0, NULL, avail, NULL)) {
        t->eof = true;
    }
    return *avail || !t->eof;
}

static int
PlatformPtyRead(pty *p, char *dest, size_t cap)
{
    win32_pty *t = p->native;
    DWORD avail, got = 0;

    if (!t || !Win32PtyAvailable(t, &avail)) {
        return PTY_HANGUP;
    }
    if (!avail) {
        Win32PtyReap(t);
        return PTY_WOULD_BLOCK;
    }
    if (avail > cap) {
        avail = (DWORD)MIN(cap, INT32_MAX);
    }
    if (t->roff < t->rlen) {
        memcpy(dest, t->rbuf + t->roff, avail);
        t->roff += avail;
        t->streaming = true;
        return (int)avail;
    }
    if (!ReadFile(t->out_r, dest, avail, &got, &t->rov) &&
        (GetLastError() != ERROR_IO_PENDING || !GetOverlappedResult(t->out_r, &t->rov, &got, TRUE))) {
        t->eof = true;
        return PTY_HANGUP;
    }
    t->streaming = got != 0;
    return got ? (int)got : PTY_WOULD_BLOCK;
}

static void
Win32PtyTimer(win32_pty *t, int64_t in_100ns)
{
    LARGE_INTEGER due = { .QuadPart = -in_100ns };

    SetWaitableTimer(t->timer, &due, 0, NULL, NULL, FALSE);
}

static void
PlatformPtyWait(pty *p, window *w, int timeout_ms)
{
    win32_pty *t;
    win32_window *ww = w ? w->native : NULL;
    HANDLE handles[4] = { 0 };
    DWORD count = 0;
    DWORD got;
    bool reaps = false;

    assert(p);
    t = p->native;
    if (ww && ww->len) {
        return;
    }
    if (t) {
        DWORD avail;

        if (!Win32PtyAvailable(t, &avail) || avail) {
            return;
        }
        /* ConPTY writes a few bytes at a time: once some came, let more pile up. */
        if (t->streaming) {
            t->streaming = false;
            Win32PtyTimer(t, WIN32_BATCH_100NS);
            MsgWaitForMultipleObjectsEx(1, &t->timer, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            return;
        }
        if (!t->reading) {
            bool now = ReadFile(t->out_r, t->rbuf, WIN32_READ_AHEAD, NULL, &t->ahead);

            if (!now && GetLastError() != ERROR_IO_PENDING) {
                t->eof = true;
                return;
            }
            t->reading = true;
            if (now) {
                return;
            }
        }
        handles[count++] = t->ready;
        if (!t->closing) {
            handles[count++] = t->proc;
            reaps = true;
        }
        /* The system's own timeouts end up to 16 ms late. */
        if (timeout_ms > 0) {
            Win32PtyTimer(t, timeout_ms * 10000ll);
            handles[count++] = t->timer;
            timeout_ms = -1;
        }
        if (t->writing) {
            handles[count++] = t->wdone;
        }
    }
    got = MsgWaitForMultipleObjectsEx(count, handles, timeout_ms < 0 ? INFINITE : (DWORD)timeout_ms, QS_ALLINPUT,
                                      MWMO_INPUTAVAILABLE);
    if (reaps && got == WAIT_OBJECT_0 + 1) {
        Win32PtyReap(t);
    }
    PlatformPtyFlush(p);
}
