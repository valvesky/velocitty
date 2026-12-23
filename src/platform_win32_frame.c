/* The window without a title bar of its own, the tab strip in its place,
   and what the strip draws with. */

#define FRAME_PERSONALIZE L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"
#define FRAME_DWM_DARK    20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */
#define FRAME_SYMBOL       10
#define FRAME_SYMBOL_LARGE 12
#define FRAME_SETTINGS     (SHELLS_MAX + 1) /* In the menu of shells. */
#define FRAME_SC_SETTINGS  0x10 /* In the window's own menu. Windows takes the low 4 bits. */

/* The manifest gives windows made while it is on today's controls. GCC links
   its own as the program's, so ours has to be asked for. */
typedef struct {
    HANDLE    context;
    ULONG_PTR cookie;
} win32_styles;

static win32_styles
Win32StylesOn(void)
{
    WCHAR path[MAX_PATH];
    ACTCTXW context = { .cbSize = sizeof context, .dwFlags = ACTCTX_FLAG_RESOURCE_NAME_VALID, .lpSource = path,
                        .lpResourceName = MAKEINTRESOURCEW(WIN32_MANIFEST_ID) };
    win32_styles s = { INVALID_HANDLE_VALUE, 0 };

    if (GetModuleFileNameW(NULL, path, MAX_PATH)) {
        s.context = CreateActCtxW(&context);
    }
    if (s.context != INVALID_HANDLE_VALUE) {
        ActivateActCtx(s.context, &s.cookie);
    }
    return s;
}

static void
Win32StylesOff(win32_styles s)
{
    if (s.context != INVALID_HANDLE_VALUE) {
        DeactivateActCtx(0, s.cookie);
        ReleaseActCtx(s.context);
    }
}

static HFONT
Win32UiSymbolFont(const WCHAR *name, UINT dpi, int size)
{
    return CreateFontW(-MulDiv(size, (int)dpi, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, name);
}

static void
Win32UiFree(win32_ui *ui)
{
    DeleteDC(ui->dc); /* First: the rest is selected in there. */
    DeleteObject(ui->bitmap);
    DeleteObject(ui->text);
    DeleteObject(ui->symbols);
    DeleteObject(ui->symbols_large);
    memset(ui, 0, sizeof *ui);
}

static HFONT
Win32UiTextFont(UINT dpi)
{
    NONCLIENTMETRICSW m = { .cbSize = sizeof m };

    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0, dpi);
    m.lfMessageFont.lfQuality = CLEARTYPE_QUALITY;
    return CreateFontIndirectW(&m.lfMessageFont);
}

/* What was loaded for the old scale goes. */
static void
Win32UiRescale(win32_window *w, UINT dpi)
{
    Win32UiFree(&w->ui);
    w->ui.dpi = dpi;
    TabsRescale(w->owner);
}

static HBITMAP
Win32UiBitmap(HDC dc, int width, int height, uint32_t **pixels)
{
    BITMAPINFO bmi = { .bmiHeader = { .biSize = sizeof bmi.bmiHeader, .biWidth = width, .biHeight = -height, .biPlanes = 1,
                                      .biBitCount = 32, .biCompression = BI_RGB } };

    return CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, (void **)pixels, NULL, 0);
}

static bool
Win32UiFit(win32_ui *ui, int width, int height)
{
    HBITMAP bitmap;

    if (width <= ui->width && height <= ui->height) {
        return true;
    }
    width = MAX(width, ui->width);
    height = MAX(height, ui->height);
    if (!ui->dc) {
        ui->dc = CreateCompatibleDC(NULL);
        SetBkMode(ui->dc, TRANSPARENT);
        SetTextColor(ui->dc, RGB(255, 255, 255));
    }
    bitmap = Win32UiBitmap(ui->dc, width, height, &ui->pixels);
    if (!bitmap) {
        return false;
    }
    SelectObject(ui->dc, bitmap);
    DeleteObject(ui->bitmap);
    ui->bitmap = bitmap;
    ui->width = width;
    ui->height = height;
    return true;
}

/* The first text of a program takes milliseconds: draw some, and throw it
   away. The font stays loaded with the program. */
static void
PlatformUiPrepare(window *w)
{
    win32_window *ww = w->native;
    HFONT font = Win32UiTextFont(GetDpiForWindow(ww->hwnd));
    HDC dc = CreateCompatibleDC(NULL);
    RECT r = { 0, 0, 256, 64 };
    uint32_t *pixels;
    HBITMAP bitmap = Win32UiBitmap(dc, r.right, r.bottom, &pixels);
    HGDIOBJ old_bitmap = SelectObject(dc, bitmap), old_font = SelectObject(dc, font);

    DrawTextW(dc, L"Velocitty", -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    GdiFlush();
    SelectObject(dc, old_font);
    SelectObject(dc, old_bitmap);
    DeleteObject(bitmap);
    DeleteObject(font);
    DeleteDC(dc);
}

/* A symbol in the middle. DrawText would give the same pixels, but it loads
   what shapes text first, and that takes longer than all of the strip. */
static void
Win32UiDrawSymbol(HDC dc, WCHAR symbol, int32_t width, int32_t height)
{
    TEXTMETRICW tm;
    WORD glyph;
    SIZE size;

    if (GetTextMetricsW(dc, &tm) && GetGlyphIndicesW(dc, &symbol, 1, &glyph, 0) == 1 && GetTextExtentPointI(dc, &glyph, 1, &size)) {
        ExtTextOutW(dc, (width - size.cx) / 2, (height - tm.tmHeight) / 2, ETO_GLYPH_INDEX, NULL, (const WCHAR *)&glyph, 1, NULL);
    }
}

/* Text, or a symbol if text is NULL, by GDI as gray coverage, so that it takes
   any color and no fringes. */
static bool
Win32UiMask(win32_ui *ui, HFONT font, const WCHAR *text, WCHAR symbol, uint8_t *mask, int32_t width, int32_t height)
{
    RECT r = { 0, 0, width, height };

    assert(width > 0 && height > 0);
    if (!Win32UiFit(ui, width, height)) {
        return false;
    }
    for (int32_t y = 0; y < height; y++) {
        memset(ui->pixels + (size_t)y * (size_t)ui->width, 0, (size_t)width * sizeof *ui->pixels);
    }
    SelectObject(ui->dc, font);
    if (text) {
        DrawTextW(ui->dc, text, -1, &r, DT_END_ELLIPSIS | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    } else {
        Win32UiDrawSymbol(ui->dc, symbol, width, height);
    }
    GdiFlush();
    for (int32_t y = 0; y < height; y++) {
        for (int32_t x = 0; x < width; x++) {
            uint32_t p = ui->pixels[(size_t)y * (size_t)ui->width + (size_t)x];

            *mask++ = (uint8_t)(((p & 0xFF) + (p >> 8 & 0xFF) + (p >> 16 & 0xFF)) / 3);
        }
    }
    return true;
}

static bool
PlatformUiText(window *w, const char *text, uint8_t *mask, int32_t width, int32_t height)
{
    win32_window *ww = w->native;
    WCHAR wide[1024];

    if (!ww || !Win32Utf8To16(text, wide, 1024)) {
        return false;
    }
    if (!ww->ui.text) {
        ww->ui.text = Win32UiTextFont(ww->ui.dpi);
    }
    return Win32UiMask(&ww->ui, ww->ui.text, wide, 0, mask, width, height);
}

static bool
PlatformUiSymbol(window *w, ui_symbol symbol, uint8_t *mask, int32_t width, int32_t height)
{
    static const WCHAR chars[] = {
        [UI_SYMBOL_NEW] = 0xE710,      [UI_SYMBOL_CLOSE] = 0xE8BB,   [UI_SYMBOL_MINIMIZE] = 0xE921,
        [UI_SYMBOL_MAXIMIZE] = 0xE922, [UI_SYMBOL_RESTORE] = 0xE923, [UI_SYMBOL_SETTINGS] = 0xE713,
    };
    win32_window *ww = w->native;
    bool large = symbol == UI_SYMBOL_NEW || symbol == UI_SYMBOL_SETTINGS;

    assert((unsigned)symbol < sizeof chars / sizeof *chars);
    if (!ww) {
        return false;
    }
    if (!ww->ui.symbols) {
        HDC dc = GetDC(NULL);
        /* Windows 11 has its own drawings of the same symbols. */
        const WCHAR *name = Win32FontFaceMatches(dc, L"Segoe Fluent Icons", L"") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";

        ReleaseDC(NULL, dc);
        ww->ui.symbols = Win32UiSymbolFont(name, ww->ui.dpi, FRAME_SYMBOL);
        ww->ui.symbols_large = Win32UiSymbolFont(name, ww->ui.dpi, FRAME_SYMBOL_LARGE);
    }
    return Win32UiMask(&ww->ui, large ? ww->ui.symbols_large : ww->ui.symbols, NULL, chars[symbol], mask, width, height);
}

static HICON
Win32UiIconOf(const char *file, int32_t size)
{
    WCHAR path[WIN32_FILE_PATH];
    HICON icon = NULL;

    /* Programs without one of their own get ours, as do Store aliases. */
    if (file[0] && Win32Utf8To16(file, path, WIN32_FILE_PATH)) {
        SHDefExtractIconW(path, 0, 0, &icon, NULL, (UINT)size);
    }
    return icon ? icon : (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(WIN32_ICON_ID), IMAGE_ICON, size, size, 0);
}

static HBITMAP
Win32UiIconBitmap(const char *file, int32_t size, uint32_t **pixels)
{
    HICON icon = Win32UiIconOf(file, size);
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bitmap = icon ? Win32UiBitmap(dc, size, size, pixels) : NULL;

    if (bitmap) {
        HGDIOBJ old = SelectObject(dc, bitmap);

        DrawIconEx(dc, 0, 0, icon, size, size, 0, NULL, DI_NORMAL);
        GdiFlush();
        SelectObject(dc, old);
    }
    DeleteDC(dc);
    if (icon) {
        DestroyIcon(icon);
    }
    return bitmap;
}

static bool
PlatformUiIcon(const char *file, int32_t size, uint32_t *pixels)
{
    uint32_t *drawn;
    HBITMAP bitmap = Win32UiIconBitmap(file, size, &drawn);

    if (!bitmap) {
        return false;
    }
    memcpy(pixels, drawn, (size_t)size * (size_t)size * sizeof *pixels);
    DeleteObject(bitmap);
    return true;
}

static bool
PlatformWindowMaximized(const window *w)
{
    const win32_window *ww = w->native;

    return ww && IsZoomed(ww->hwnd);
}

static ui_pointer
PlatformWindowPointer(window *w)
{
    win32_window *ww = w->native;
    ui_pointer out = { -1, -1, (GetKeyState(VK_LBUTTON) & 0x8000) != 0 };
    POINT pt;

    if (ww && GetCursorPos(&pt) && (w->tabs->captured || WindowFromPoint(pt) == ww->hwnd)) {
        ScreenToClient(ww->hwnd, &pt);
        out.x = pt.x;
        out.y = pt.y;
    }
    return out;
}

static void
PlatformWindowCapture(window *w, bool on)
{
    win32_window *ww = w->native;

    if (!ww) {
        return;
    }
    if (on) {
        SetCapture(ww->hwnd);
    } else {
        ReleaseCapture();
    }
}

static void
PlatformWindowPush(window *w, const event *ev)
{
    if (w->native) {
        Win32Push(w->native, *ev);
    }
}

static void
PlatformWindowPresentTabs(window *w, const uint32_t *pixels, uint32_t width, uint32_t height)
{
    win32_window *ww = w->native;

    if (ww && ww->hdc && !IsIconic(ww->hwnd)) {
        Win32Present(ww, pixels, 0, 0, width, height, width);
    }
}

/* Ask for a shell in a menu under anchor. -1 if none was picked. The
   settings are in there too, and come as an event. */
static int
PlatformWindowPickShell(window *w, ui_rect anchor)
{
    win32_window *ww = w->native;
    HBITMAP icons[SHELLS_MAX] = { 0 };
    HMENU menu = CreatePopupMenu();
    TPMPARAMS keep = { .cbSize = sizeof keep };
    RECT r = { anchor.x0, anchor.y0, anchor.x1, anchor.y1 };
    uint32_t *pixels;
    POINT at;
    MSG msg;
    int picked;

    assert(ww);
    if (!menu) {
        return -1;
    }
    Win32ShellsFind();
    for (int i = 0; i < win32_shells_len; i++) {
        WCHAR name[SHELLS_ARG];
        MENUITEMINFOW item = { .cbSize = sizeof item, .fMask = MIIM_ID | MIIM_STRING | MIIM_BITMAP, .wID = (UINT)i + 1, .dwTypeData = name };

        Win32Utf8To16(win32_shells[i].about.name, name, SHELLS_ARG);
        icons[i] = Win32UiIconBitmap(win32_shells[i].about.icon, TabsPx(w, TABS_ICON), &pixels);
        item.hbmpItem = icons[i];
        InsertMenuItemW(menu, (UINT)i, TRUE, &item);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, FRAME_SETTINGS, L"Settings\tCtrl+,");
    MapWindowPoints(ww->hwnd, NULL, (POINT *)&r, 2);
    keep.rcExclude = r;
    picked = (int)TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_VERTICAL, r.left,
                                   r.bottom + TabsPx(w, 4), ww->hwnd, &keep);
    DestroyMenu(menu);
    for (int i = 0; i < win32_shells_len; i++) {
        DeleteObject(icons[i]);
    }
    if (!picked && GetCursorPos(&at) && PtInRect(&r, at)) {
        /* The click on the button that shut the menu must not reopen it. */
        PeekMessageW(&msg, ww->hwnd, WM_LBUTTONDOWN, WM_LBUTTONDOWN, PM_REMOVE);
    }
    TabsHover(w);
    if (picked == FRAME_SETTINGS) {
        Win32Push(ww, (event){ .kind = EVENT_SETTINGS_OPEN });
        return -1;
    }
    return picked - 1;
}

/* Give the window's title bar the theme of apps, and tell whether it is dark. */
static bool
Win32FrameDark(HWND hwnd)
{
    DWORD light = 1, size = sizeof light;
    BOOL dark;

    RegGetValueW(HKEY_CURRENT_USER, FRAME_PERSONALIZE, L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &light, &size);
    dark = !light;
    DwmSetWindowAttribute(hwnd, FRAME_DWM_DARK, &dark, sizeof dark);
    return dark;
}

static void
Win32FrameTheme(win32_window *w)
{
    TabsSetLight(w->owner, !Win32FrameDark(w->hwnd));
}

static int
Win32FrameThickness(UINT dpi)
{
    return GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

/* Make the title bar client area. The other edges keep their borders. */
static LRESULT
Win32FrameCalcSize(win32_window *w, WPARAM wparam, LPARAM lparam)
{
    RECT *r = (RECT *)lparam; /* The first of NCCALCSIZE_PARAMS too. */
    LONG top = r->top;
    LRESULT res = DefWindowProcW(w->hwnd, WM_NCCALCSIZE, wparam, lparam);
    APPBARDATA bar = { .cbSize = sizeof bar };

    if (res) {
        return res;
    }
    r->top = top;
    if (!IsZoomed(w->hwnd)) {
        return 0;
    }
    /* A maximized window hangs over the edges by its border. */
    r->top += Win32FrameThickness(GetDpiForWindow(w->hwnd));
    /* Covered whole, an edge would not bring back a hidden taskbar. */
    if (SHAppBarMessage(ABM_GETSTATE, &bar) & ABS_AUTOHIDE) {
        MONITORINFO mi = { .cbSize = sizeof mi };

        GetMonitorInfoW(MonitorFromWindow(w->hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        bar.rc = mi.rcMonitor;
        for (bar.uEdge = ABE_LEFT; bar.uEdge <= ABE_BOTTOM; bar.uEdge++) {
            if (SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &bar)) {
                r->left += bar.uEdge == ABE_LEFT ? 2 : 0;
                r->top += bar.uEdge == ABE_TOP ? 2 : 0;
                r->right -= bar.uEdge == ABE_RIGHT ? 2 : 0;
                r->bottom -= bar.uEdge == ABE_BOTTOM ? 2 : 0;
            }
        }
    }
    return 0;
}

static LRESULT
Win32FrameHitTest(win32_window *w, LPARAM lparam)
{
    LRESULT hit = DefWindowProcW(w->hwnd, WM_NCHITTEST, 0, lparam);
    POINT pt = { (short)LOWORD(lparam), (short)HIWORD(lparam) };

    if (hit != HTCLIENT) {
        return hit;
    }
    ScreenToClient(w->hwnd, &pt);
    if (!IsZoomed(w->hwnd) && pt.y < TabsPx(w->owner, TABS_HEIGHT - TABS_TAB_H)) {
        return HTTOP;
    }
    switch (TabsHit(w->owner, pt.x, pt.y).kind) {
    case TAB_PART_MINIMIZE: return HTMINBUTTON;
    case TAB_PART_MAXIMIZE: return HTMAXBUTTON; /* Brings up the snap layouts. */
    case TAB_PART_CLOSE: return HTCLOSE;
    case TAB_PART_GRIP: return HTCAPTION;
    default: return HTCLIENT;
    }
}

/* The caption buttons, which Windows would otherwise draw itself. */
static bool
Win32FrameButton(win32_window *w, UINT msg, WPARAM hit)
{
    tab_part_kind kind = hit == HTMINBUTTON ? TAB_PART_MINIMIZE : hit == HTMAXBUTTON ? TAB_PART_MAXIMIZE : hit == HTCLOSE ? TAB_PART_CLOSE : TAB_PART_NONE;

    if (msg != WM_NCLBUTTONUP) {
        if (kind) {
            TabsHold(w->owner, kind);
        }
    } else if (TabsLetGo(w->owner, kind)) {
        PostMessageW(w->hwnd, WM_SYSCOMMAND,
                     kind == TAB_PART_MINIMIZE ? SC_MINIMIZE : kind == TAB_PART_CLOSE ? SC_CLOSE : IsZoomed(w->hwnd) ? SC_RESTORE : SC_MAXIMIZE, 0);
    }
    return kind != TAB_PART_NONE;
}

/* The window's own menu, at a point of the strip. Windows opens it only on
   what it takes for a title bar, which the tabs and buttons are not. */
static void
Win32FrameMenu(win32_window *w, POINT at)
{
    HMENU menu = GetSystemMenu(w->hwnd, FALSE);
    UINT whole = IsZoomed(w->hwnd) ? MF_ENABLED : MF_GRAYED, part = IsZoomed(w->hwnd) ? MF_GRAYED : MF_ENABLED;
    int picked;

    EnableMenuItem(menu, SC_RESTORE, whole);
    EnableMenuItem(menu, SC_MOVE, part);
    EnableMenuItem(menu, SC_SIZE, part);
    EnableMenuItem(menu, SC_MAXIMIZE, part);
    ClientToScreen(w->hwnd, &at);
    picked = (int)TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, at.x, at.y, w->hwnd, NULL);
    if (picked) {
        PostMessageW(w->hwnd, WM_SYSCOMMAND, (WPARAM)picked, MAKELPARAM(at.x, at.y));
    }
    TabsHover(w->owner);
}

/* Ask before a close takes several shells with it. */
static bool
Win32FrameConfirm(win32_window *w)
{
    win32_styles styles;
    int answer;

    if (w->owner->tabs->count < 2) {
        return true;
    }
    styles = Win32StylesOn();
    answer = MessageBoxW(w->hwnd, L"Do you want to close all tabs?", L"Velocitty", MB_OKCANCEL | MB_ICONWARNING);
    Win32StylesOff(styles);
    return answer == IDOK;
}

static void
Win32FrameTrack(win32_window *w, DWORD flags)
{
    TRACKMOUSEEVENT track = { sizeof track, TME_LEAVE | flags, w->hwnd, 0 };

    TrackMouseEvent(&track);
    TabsHover(w->owner);
}

/* Messages the frame and the strip take whole. */
static bool
Win32FrameMessage(win32_window *w, UINT msg, WPARAM wparam, LPARAM lparam, LRESULT *res)
{
    window *o = w->owner;
    tabs *t = o->tabs;
    POINT pt = { (short)LOWORD(lparam), (short)HIWORD(lparam) };

    *res = 0;
    switch (msg) {
    case WM_NCCALCSIZE:
        *res = Win32FrameCalcSize(w, wparam, lparam);
        return true;
    case WM_NCHITTEST:
        *res = Win32FrameHitTest(w, lparam);
        return true;
    case WM_NCACTIVATE:
        TabsSetFocused(o, wparam != 0);
        return false;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lparam)->ptMinTrackSize.x = TabsMinWidth(o) + 2 * Win32FrameThickness(GetDpiForWindow(w->hwnd));
        return true;
    case WM_SETTINGCHANGE:
        Win32FrameTheme(w);
        return false;
    case WM_NCMOUSEMOVE:
        Win32FrameTrack(w, TME_NONCLIENT);
        return wparam == HTMINBUTTON || wparam == HTMAXBUTTON || wparam == HTCLOSE;
    case WM_MOUSELEAVE:
    case WM_NCMOUSELEAVE:
        TabsHover(o);
        return false;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
    case WM_NCLBUTTONUP:
        return Win32FrameButton(w, msg, wparam);
    case WM_CAPTURECHANGED:
        if (t->captured && (HWND)lparam != w->hwnd) {
            t->captured = false; /* Gone already: nothing to give back. */
            TabsRelease(o);
            TabsDraw(o);
        }
        return false;
    case WM_MOUSEMOVE:
        if (t->captured) {
            TabsDrag(o, pt.x);
            return true;
        }
        Win32FrameTrack(w, 0);
        return false;
    case WM_LBUTTONUP:
        if (t->captured) {
            TabsLift(o, pt.x, pt.y);
            return true;
        }
        return GetCapture() != w->hwnd && pt.y < TabsHeight(o);
    case WM_MOUSEWHEEL:
        ScreenToClient(w->hwnd, &pt);
        return pt.y < TabsHeight(o);
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
        if (t->captured) {
            return true;
        }
        if (GetCapture() == w->hwnd || pt.y >= TabsHeight(o)) {
            return false; /* The terminal's, even above it while a drag lasts. */
        }
        if (msg == WM_LBUTTONDOWN) {
            TabsPress(o, pt.x, pt.y);
        } else if (msg == WM_MBUTTONUP) {
            TabsMiddle(o, pt.x, pt.y);
        } else if (msg == WM_RBUTTONUP) {
            Win32FrameMenu(w, pt);
        }
        return true;
    case WM_SYSCOMMAND:
        if ((wparam & 0xFFF0) != FRAME_SC_SETTINGS) {
            return false;
        }
        Win32Push(w, (event){ .kind = EVENT_SETTINGS_OPEN });
        return true;
    default:
        return false;
    }
}
