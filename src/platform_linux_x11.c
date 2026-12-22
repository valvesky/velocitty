#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/cursorfont.h>
#include <X11/Xutil.h>

#include <locale.h>

#define X11_LIBRARY   "libX11.so.6"
#define X11_PROP_SLACK 1024
#define X11_TEXT_MAX  (1u << 16)
#define X11_BASE_DPI  96.0f

#define X11_API(X)                                                                                              \
    X(XOpenDisplay, Display *, (const char *))                                                                  \
    X(XCloseDisplay, int, (Display *))                                                                          \
    X(XCreateSimpleWindow, Window,                                                                              \
      (Display *, Window, int, int, unsigned int, unsigned int, unsigned int, unsigned long, unsigned long))    \
    X(XDestroyWindow, int, (Display *, Window))                                                                 \
    X(XMapWindow, int, (Display *, Window))                                                                     \
    X(XStoreName, int, (Display *, Window, const char *))                                                       \
    X(XInternAtom, Atom, (Display *, const char *, Bool))                                                       \
    X(XSetWMProtocols, Status, (Display *, Window, Atom *, int))                                                \
    X(XSelectInput, int, (Display *, Window, long))                                                             \
    X(XChangeProperty, int, (Display *, Window, Atom, Atom, int, int, const unsigned char *, int))              \
    X(XCreateGC, GC, (Display *, Drawable, unsigned long, XGCValues *))                                         \
    X(XFreeGC, int, (Display *, GC))                                                                            \
    X(XCreateImage, XImage *,                                                                                   \
      (Display *, Visual *, unsigned int, int, int, char *, unsigned int, unsigned int, int, int))              \
    X(XPutImage, int, (Display *, Drawable, GC, XImage *, int, int, int, int, unsigned int, unsigned int))      \
    X(XFlush, int, (Display *))                                                                                 \
    X(XPending, int, (Display *))                                                                               \
    X(XNextEvent, int, (Display *, XEvent *))                                                                   \
    X(XFilterEvent, Bool, (XEvent *, Window))                                                                   \
    X(XLookupString, int, (XKeyEvent *, char *, int, KeySym *, XComposeStatus *))                               \
    X(Xutf8LookupString, int, (XIC, XKeyPressedEvent *, char *, int, KeySym *, Status *))                       \
    X(XSupportsLocale, Bool, (void))                                                                            \
    X(XSetLocaleModifiers, char *, (const char *))                                                              \
    X(XOpenIM, XIM, (Display *, struct _XrmHashBucketRec *, char *, char *))                                    \
    X(XCloseIM, Status, (XIM))                                                                                  \
    X(XCreateIC, XIC, (XIM, ...))                                                                               \
    X(XDestroyIC, void, (XIC))                                                                                  \
    X(XGetICValues, char *, (XIC, ...))                                                                         \
    X(XSetICFocus, void, (XIC))                                                                                 \
    X(XUnsetICFocus, void, (XIC))                                                                               \
    X(XCreateFontCursor, Cursor, (Display *, unsigned int))                                                     \
    X(XDefineCursor, int, (Display *, Window, Cursor))                                                          \
    X(XFreeCursor, int, (Display *, Cursor))                                                                    \
    X(XResourceManagerString, char *, (Display *))                                                               \
    X(XSetErrorHandler, XErrorHandler, (XErrorHandler))                                                         \
    X(XSetSelectionOwner, int, (Display *, Atom, Window, Time))                                                 \
    X(XConvertSelection, int, (Display *, Atom, Atom, Atom, Window, Time))                                      \
    X(XGetWindowProperty, int,                                                                                  \
      (Display *, Window, Atom, long, long, Bool, Atom, Atom *, int *, unsigned long *, unsigned long *,        \
       unsigned char **))                                                                                       \
    X(XDeleteProperty, int, (Display *, Window, Atom))                                                          \
    X(XSendEvent, Status, (Display *, Window, Bool, long, XEvent *))                                            \
    X(XMaxRequestSize, long, (Display *))                                                                       \
    X(XExtendedMaxRequestSize, long, (Display *))                                                               \
    X(XFree, int, (void *))

typedef struct {
#define X(name, ret, args) ret(*name) args;
    X11_API(X)
#undef X
} x11_api;

typedef struct {
    linux_queue q;
    Window      window;
    GC          gc;
    XImage     *image;
    XIC         ic;
    Cursor      cursor;
    float       scale;
} x11_window;

static x11_api x11;
static void *x11_lib;
static Display *x11_display;
static XIM x11_im;
static Atom x11_wm_delete;
static Atom x11_utf8;
static Atom x11_clipboard;
static Atom x11_targets;
static Atom x11_text;
static Atom x11_incr;
static Atom x11_paste_prop;
static str_buf x11_paste;
static bool x11_paste_incr;
static bool x11_paste_latin;

static bool
X11Load(void)
{
    if (x11_lib) {
        return true;
    }
    x11_lib = dlopen(X11_LIBRARY, RTLD_LAZY | RTLD_LOCAL);
    if (!x11_lib) {
        return false;
    }
#define X(name, ret, args) *(void **)&x11.name = dlsym(x11_lib, #name);
    X11_API(X)
#undef X
#define X(name, ret, args) || !x11.name
    if (0 X11_API(X)) {
        dlclose(x11_lib);
        x11_lib = NULL;
        return false;
    }
#undef X
    return true;
}

/* A window that asked for our selection may be gone by the time it is
   answered; Xlib's own handler would exit. */
static int
X11Error(Display *display, XErrorEvent *e)
{
    (void)display, (void)e;
    return 0;
}

static bool
X11Init(void)
{
    if (!X11Load()) {
        return false;
    }
    x11_display = x11.XOpenDisplay(NULL);
    if (!x11_display) {
        return false;
    }
    setlocale(LC_CTYPE, "");
    if (x11.XSupportsLocale()) {
        if (x11.XSetLocaleModifiers("")) {
            x11_im = x11.XOpenIM(x11_display, NULL, NULL, NULL);
        }
        if (!x11_im && x11.XSetLocaleModifiers("@im=none")) {
            x11_im = x11.XOpenIM(x11_display, NULL, NULL, NULL);
        }
    }
    x11_wm_delete = x11.XInternAtom(x11_display, "WM_DELETE_WINDOW", False);
    x11_utf8 = x11.XInternAtom(x11_display, "UTF8_STRING", False);
    x11_clipboard = x11.XInternAtom(x11_display, "CLIPBOARD", False);
    x11_targets = x11.XInternAtom(x11_display, "TARGETS", False);
    x11_text = x11.XInternAtom(x11_display, "TEXT", False);
    x11_incr = x11.XInternAtom(x11_display, "INCR", False);
    x11_paste_prop = x11.XInternAtom(x11_display, "VELOCITTY_PASTE", False);
    x11.XSetErrorHandler(X11Error);
    return true;
}

static void
X11Quit(void)
{
    if (x11_im) {
        x11.XCloseIM(x11_im);
    }
    if (x11_display) {
        x11.XCloseDisplay(x11_display);
    }
    x11_im = NULL;
    x11_display = NULL;
    StrBufFree(&x11_paste);
    x11_paste_incr = false;
}

/* Xft.dpi from the resource database, the scale desktops set for X11. */
static float
X11Dpi(void)
{
    const char *db = x11.XResourceManagerString(x11_display);
    str rest = StrCstr(db ? db : ""), line, key, value;
    float dpi;

    while (StrSplit(&rest, '\n', &line)) {
        if (StrCut(line, ':', &key, &value) && StrEq(StrTrim(key), STR("Xft.dpi")) &&
            StrParseFloat(StrTrim(value), &dpi) && dpi >= X11_BASE_DPI / 2 && dpi <= X11_BASE_DPI * 8) {
            return dpi / X11_BASE_DPI;
        }
    }
    return 1.0f;
}

static key_mod
X11Mods(unsigned int state)
{
    key_mod m = { 0 };

    m.shift = (state & ShiftMask) != 0;
    m.ctrl = (state & ControlMask) != 0;
    m.alt = (state & Mod1Mask) != 0;
    m.super = (state & Mod4Mask) != 0;
    return m;
}

static bool
X11Resize(window *w, uint32_t width, uint32_t height)
{
    x11_window *xw = w->native;
    framebuffer *fb = &w->fb;
    int screen = DefaultScreen(x11_display);
    uint32_t *pixels;
    XImage *image;

    if (!width || !height || (width == fb->width && height == fb->height)) {
        return false;
    }
    pixels = realloc(fb->pixels, (size_t)width * height * sizeof *pixels);
    if (!pixels) {
        return false;
    }
    memset(pixels, 0, (size_t)width * height * sizeof *pixels);
    fb->pixels = pixels;
    fb->width = width;
    fb->height = height;
    fb->stride = width;
    if (xw->image) {
        xw->image->data = NULL;
        XDestroyImage(xw->image);
    }
    image = x11.XCreateImage(x11_display, DefaultVisual(x11_display, screen), (unsigned)DefaultDepth(x11_display, screen),
                             ZPixmap, 0, (char *)pixels, width, height, 32, (int)(width * sizeof *pixels));
    xw->image = image;
    return image != NULL;
}

static void
X11SetName(x11_window *xw, const char *title)
{
    x11.XStoreName(x11_display, xw->window, title);
    x11.XChangeProperty(x11_display, xw->window, x11.XInternAtom(x11_display, "_NET_WM_NAME", False), x11_utf8, 8,
                        PropModeReplace, (const unsigned char *)title, (int)strlen(title));
}

static void
X11SetClass(x11_window *xw, const char *class_name)
{
    char buf[512];
    size_t n = strlen(class_name);

    if (!n || n > sizeof buf / 2 - 1) {
        return;
    }
    memcpy(buf, class_name, n + 1);
    memcpy(buf + n + 1, class_name, n + 1);
    x11.XChangeProperty(x11_display, xw->window, XA_WM_CLASS, XA_STRING, 8, PropModeReplace, (const unsigned char *)buf,
                        (int)(2 * n + 2));
}

static void
X11WindowSetPointer(window *w, cursor_shape shape)
{
    static const unsigned int glyphs[] = {
        [CURSOR_SHAPE_DEFAULT] = XC_xterm, [CURSOR_SHAPE_TEXT] = XC_xterm,          [CURSOR_SHAPE_HAND] = XC_hand2,
        [CURSOR_SHAPE_WAIT] = XC_watch,    [CURSOR_SHAPE_CROSSHAIR] = XC_crosshair, [CURSOR_SHAPE_NOT_ALLOWED] = XC_X_cursor,
        [CURSOR_SHAPE_HELP] = XC_question_arrow,
    };
    x11_window *xw = w->native;
    Cursor cursor = x11.XCreateFontCursor(x11_display, glyphs[shape]);

    if (!cursor) {
        return;
    }
    x11.XDefineCursor(x11_display, xw->window, cursor);
    if (xw->cursor) {
        x11.XFreeCursor(x11_display, xw->cursor);
    }
    xw->cursor = cursor;
    x11.XFlush(x11_display);
}

static int
X11WindowOpen(window *w, const char *title, const char *class_name, uint32_t width, uint32_t height)
{
    long mask = KeyPressMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | StructureNotifyMask |
                FocusChangeMask | ExposureMask | PropertyChangeMask;
    int screen = DefaultScreen(x11_display);
    x11_window *xw = calloc(1, sizeof *xw);
    unsigned long pid = (unsigned long)getpid();

    if (!xw) {
        return -1;
    }
    w->native = xw;
    xw->window = x11.XCreateSimpleWindow(x11_display, RootWindow(x11_display, screen), 0, 0, width, height, 0,
                                         BlackPixel(x11_display, screen), BlackPixel(x11_display, screen));
    if (!xw->window) {
        PlatformWindowClose(w);
        return -1;
    }
    if (x11_im) {
        long filter = 0;

        xw->ic = x11.XCreateIC(x11_im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing, XNClientWindow, xw->window,
                               XNFocusWindow, xw->window, NULL);
        if (xw->ic && !x11.XGetICValues(xw->ic, XNFilterEvents, &filter, NULL)) {
            mask |= filter;
        }
    }
    x11.XSelectInput(x11_display, xw->window, mask);
    x11.XSetWMProtocols(x11_display, xw->window, &x11_wm_delete, 1);
    x11.XChangeProperty(x11_display, xw->window, x11.XInternAtom(x11_display, "_NET_WM_PID", False), XA_CARDINAL, 32,
                        PropModeReplace, (const unsigned char *)&pid, 1);
    X11SetName(xw, title ? title : IDENTITY_PROGRAM);
    X11SetClass(xw, class_name ? class_name : IDENTITY_PROGRAM);
    X11WindowSetPointer(w, CURSOR_SHAPE_TEXT);
    xw->gc = x11.XCreateGC(x11_display, xw->window, 0, NULL);
    xw->scale = X11Dpi();
    if (!xw->gc || !X11Resize(w, width ? width : 1, height ? height : 1)) {
        PlatformWindowClose(w);
        return -1;
    }
    x11.XMapWindow(x11_display, xw->window);
    x11.XFlush(x11_display);
    return 0;
}

static void
X11WindowClose(window *w)
{
    x11_window *xw = w->native;

    if (xw->image) {
        xw->image->data = NULL;
        XDestroyImage(xw->image);
    }
    if (xw->ic) {
        x11.XDestroyIC(xw->ic);
    }
    if (xw->gc) {
        x11.XFreeGC(x11_display, xw->gc);
    }
    if (xw->cursor) {
        x11.XFreeCursor(x11_display, xw->cursor);
    }
    if (xw->window) {
        x11.XDestroyWindow(x11_display, xw->window);
    }
    x11.XFlush(x11_display);
    free(xw);
    w->native = NULL;
}

static float
X11WindowScale(window *w)
{
    return ((x11_window *)w->native)->scale;
}

static void
X11WindowPresent(window *w, uint32_t y, uint32_t h)
{
    x11_window *xw = w->native;

    if (!xw->image) {
        return;
    }
    x11.XPutImage(x11_display, xw->window, xw->gc, xw->image, 0, (int)y, 0, (int)y, w->fb.width, h);
    x11.XFlush(x11_display);
}

static int
X11EventFd(void)
{
    return ConnectionNumber(x11_display);
}

static void
X11WindowSetTitle(window *w, const char *title)
{
    X11SetName(w->native, title);
    x11.XFlush(x11_display);
}

static void
X11Key(x11_window *xw, XKeyEvent *key)
{
    char buf[256], *text = buf;
    KeySym sym = NoSymbol;
    Status status = XLookupBoth;
    key_mod m = X11Mods(key->state);
    int n;

    if (xw->ic) {
        n = x11.Xutf8LookupString(xw->ic, key, buf, sizeof buf, &sym, &status);
        if (status == XBufferOverflow && n > 0 && (unsigned)n <= X11_TEXT_MAX && (text = malloc((size_t)n))) {
            n = x11.Xutf8LookupString(xw->ic, key, text, n, &sym, &status);
        }
        if (status == XLookupNone || status == XBufferOverflow) {
            n = 0;
            sym = NoSymbol;
        } else if (status == XLookupChars) {
            sym = NoSymbol;
            memset(&m, 0, sizeof m);
        } else if (status == XLookupKeySym) {
            n = 0;
        }
    } else {
        char latin[sizeof buf / 2];
        int got = x11.XLookupString(key, latin, sizeof latin, &sym, NULL);

        n = 0;
        for (int i = 0; i < got; i++) {
            uint8_t c = (uint8_t)latin[i];

            if (c < 0x80) {
                buf[n++] = (char)c;
            } else {
                buf[n++] = (char)(0xC0 | c >> 6);
                buf[n++] = (char)(0x80 | (c & 0x3F));
            }
        }
    }
    if (n >= 0 && (n || sym != NoSymbol)) {
        LinuxKeyPress(&xw->q, (uint32_t)sym, m, text, (size_t)n);
    }
    if (text != buf) {
        free(text);
    }
}

static void
X11WindowSetOpacity(window *w, uint8_t alpha)
{
    unsigned long value = alpha * 0x01010101ul;

    x11.XChangeProperty(x11_display, ((x11_window *)w->native)->window,
                        x11.XInternAtom(x11_display, "_NET_WM_WINDOW_OPACITY", False), XA_CARDINAL, 32, PropModeReplace,
                        (const unsigned char *)&value, 1);
    x11.XFlush(x11_display);
}

static void
X11WindowSetClass(window *w, const char *class_name)
{
    X11SetClass(w->native, class_name);
    x11.XFlush(x11_display);
}

static Atom
X11Selection(clipboard which)
{
    return which == CLIPBOARD_PRIMARY ? XA_PRIMARY : x11_clipboard;
}

static void
X11WindowOwnClip(window *w, clipboard which)
{
    x11.XSetSelectionOwner(x11_display, X11Selection(which), ((x11_window *)w->native)->window, CurrentTime);
    x11.XFlush(x11_display);
}

static void
X11WindowRequestPaste(window *w, clipboard from)
{
    x11_paste_latin = false;
    x11_paste_incr = false;
    x11.XConvertSelection(x11_display, X11Selection(from), x11_utf8, x11_paste_prop, ((x11_window *)w->native)->window,
                          CurrentTime);
    x11.XFlush(x11_display);
}

/* Another client pastes what we own. */
static void
X11AnswerSelection(const XSelectionRequestEvent *req)
{
    const str_buf *clip = &linux_clip[req->selection == XA_PRIMARY ? CLIPBOARD_PRIMARY : CLIPBOARD_CLIPBOARD];
    long words = x11.XExtendedMaxRequestSize(x11_display);
    str text = StrBufView(clip);
    XEvent ev;

    memset(&ev, 0, sizeof ev);
    ev.xselection.type = SelectionNotify;
    ev.xselection.display = req->display;
    ev.xselection.requestor = req->requestor;
    ev.xselection.selection = req->selection;
    ev.xselection.target = req->target;
    ev.xselection.time = req->time;
    words = words ? words : x11.XMaxRequestSize(x11_display);
    if (req->property != None && req->target == x11_targets) {
        Atom targets[] = { x11_targets, x11_utf8, XA_STRING, x11_text };

        x11.XChangeProperty(x11_display, req->requestor, req->property, XA_ATOM, 32, PropModeReplace,
                            (const unsigned char *)targets, sizeof targets / sizeof *targets);
        ev.xselection.property = req->property;
    } else if (req->property != None && (req->target == x11_utf8 || req->target == x11_text || req->target == XA_STRING) &&
               text.len + X11_PROP_SLACK < (size_t)words * 4) {
        x11.XChangeProperty(x11_display, req->requestor, req->property, req->target == XA_STRING ? XA_STRING : x11_utf8, 8,
                            PropModeReplace, (const unsigned char *)text.ptr, (int)text.len);
        ev.xselection.property = req->property;
    }
    x11.XSendEvent(x11_display, req->requestor, False, 0, &ev);
    x11.XFlush(x11_display);
}

static void
X11FinishPaste(window *w, bool latin)
{
    size_t n = 0;
    char *text = malloc(2 * x11_paste.len + 1);

    if (text) {
        for (size_t i = 0; i < x11_paste.len; i++) {
            uint8_t c = (uint8_t)x11_paste.ptr[i];

            if (!latin || c < 0x80) {
                text[n++] = (char)c;
            } else {
                text[n++] = (char)(0xC0 | c >> 6);
                text[n++] = (char)(0x80 | (c & 0x3F));
            }
        }
        text[n] = 0;
        LinuxPushPaste(w, &((x11_window *)w->native)->q, text, n);
    }
    StrBufFree(&x11_paste);
}

/* Read the paste property: all of the text, or with INCR its next piece
   (an empty one ends it). */
static void
X11ReadPaste(window *w)
{
    x11_window *xw = w->native;
    unsigned char *data = NULL;
    unsigned long n = 0, left = 0;
    Atom type = None;
    int format = 0;
    bool ok = x11.XGetWindowProperty(x11_display, xw->window, x11_paste_prop, 0, LINUX_CLIP_MAX / 4, False, AnyPropertyType,
                                     &type, &format, &n, &left, &data) == Success;

    if (ok && type == x11_incr && !x11_paste_incr) {
        StrBufClear(&x11_paste);
        x11_paste_incr = true;
    } else if (ok && format == 8 && !left && (type == x11_utf8 || type == x11_text || type == XA_STRING) &&
               x11_paste.len + n <= LINUX_CLIP_MAX && StrBufAppend(&x11_paste, (str){ (const char *)data, n })) {
        if (n) {
            x11_paste_latin = type == XA_STRING;
        }
        if (!x11_paste_incr || !n) {
            x11_paste_incr = false;
            X11FinishPaste(w, x11_paste_latin);
        }
    } else {
        x11_paste_incr = false;
        StrBufFree(&x11_paste);
    }
    if (data) {
        x11.XFree(data);
    }
    x11.XDeleteProperty(x11_display, xw->window, x11_paste_prop);
    x11.XFlush(x11_display);
}

static void
X11SelectionArrived(window *w, const XSelectionEvent *sel)
{
    if (sel->property != None) {
        StrBufClear(&x11_paste);
        X11ReadPaste(w);
    } else if (sel->target == x11_utf8) {
        x11.XConvertSelection(x11_display, sel->selection, XA_STRING, x11_paste_prop, sel->requestor, CurrentTime);
        x11.XFlush(x11_display);
    }
}

static void
X11Translate(window *w, XEvent *xe)
{
    x11_window *xw = w->native;
    event ev;

    memset(&ev, 0, sizeof ev);
    switch (xe->type) {
    case ClientMessage:
        if ((Atom)xe->xclient.data.l[0] == x11_wm_delete) {
            ev.kind = EVENT_QUIT;
            LinuxQueuePush(&xw->q, ev);
        }
        break;
    case KeyPress:
        X11Key(xw, &xe->xkey);
        break;
    case ButtonPress:
    case ButtonRelease: {
        unsigned int b = xe->xbutton.button;
        key_mod m = X11Mods(xe->xbutton.state);

        if (b == Button4 || b == Button5) {
            if (xe->type == ButtonPress) {
                ev.kind = EVENT_MOUSE_WHEEL;
                ev.wheel = (mouse_wheel){ b == Button4, xe->xbutton.x, xe->xbutton.y, m, 1, 1 };
                LinuxQueuePush(&xw->q, ev);
            }
            break;
        }
        if (b < Button1 || b > Button3) {
            break;
        }
        ev.kind = xe->type == ButtonPress ? EVENT_MOUSE_DOWN : EVENT_MOUSE_UP;
        ev.mouse = (mouse_input){ b == Button3 ? MOUSE_BUTTON_RIGHT : b == Button2 ? MOUSE_BUTTON_MIDDLE : MOUSE_BUTTON_LEFT,
                                  xe->xbutton.x, xe->xbutton.y, m, (uint32_t)(PlatformTime() / 1000000) };
        LinuxQueuePush(&xw->q, ev);
        break;
    }
    case MotionNotify:
        ev.kind = EVENT_MOUSE_MOVE;
        ev.mouse = (mouse_input){ MOUSE_BUTTON_NONE, xe->xmotion.x, xe->xmotion.y, X11Mods(xe->xmotion.state),
                                  (uint32_t)(PlatformTime() / 1000000) };
        if (xw->q.len && xw->q.e[(xw->q.head + xw->q.len - 1) % LINUX_QUEUE].kind == EVENT_MOUSE_MOVE) {
            xw->q.e[(xw->q.head + xw->q.len - 1) % LINUX_QUEUE] = ev;
        } else {
            LinuxQueuePush(&xw->q, ev);
        }
        break;
    case FocusIn:
    case FocusOut:
        if (xe->xfocus.mode == NotifyGrab || xe->xfocus.mode == NotifyUngrab) {
            break;
        }
        if (xw->ic) {
            (xe->type == FocusIn ? x11.XSetICFocus : x11.XUnsetICFocus)(xw->ic);
        }
        ev.kind = xe->type == FocusIn ? EVENT_FOCUS_GAINED : EVENT_FOCUS_LOST;
        LinuxQueuePush(&xw->q, ev);
        break;
    case Expose:
        if (!xe->xexpose.count) {
            ev.kind = EVENT_REDRAW;
            LinuxQueuePush(&xw->q, ev);
        }
        break;
    case SelectionRequest:
        X11AnswerSelection(&xe->xselectionrequest);
        break;
    case SelectionNotify:
        X11SelectionArrived(w, &xe->xselection);
        break;
    case PropertyNotify:
        if (x11_paste_incr && xe->xproperty.state == PropertyNewValue && xe->xproperty.atom == x11_paste_prop) {
            X11ReadPaste(w);
        }
        break;
    case ConfigureNotify:
        if (X11Resize(w, (uint32_t)xe->xconfigure.width, (uint32_t)xe->xconfigure.height)) {
            ev.kind = EVENT_RESIZE;
            LinuxQueuePush(&xw->q, ev);
        }
        break;
    default:
        break;
    }
}

static bool
X11WindowPollEvent(window *w, event *ev)
{
    x11_window *xw = w->native;
    XEvent xe;

    while (!xw->q.len && x11.XPending(x11_display)) {
        x11.XNextEvent(x11_display, &xe);
        if (!x11.XFilterEvent(&xe, None) && xe.xany.window == xw->window) {
            X11Translate(w, &xe);
        }
    }
    return LinuxQueuePop(&xw->q, ev);
}

static int
X11WaitBegin(window *w, struct pollfd *pfd)
{
    x11_window *xw = w->native;

    if (xw->q.len || x11.XPending(x11_display)) {
        return -1;
    }
    pfd[0].fd = ConnectionNumber(x11_display);
    pfd[0].events = POLLIN;
    pfd[0].revents = 0;
    return 1;
}
