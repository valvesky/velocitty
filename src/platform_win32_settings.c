/* The settings window: a dialog of Windows' own controls, a row for each
   setting it is given. It runs along with the terminal, which goes on. */

#define SETTINGS_MARGIN    16
#define SETTINGS_LABEL_W   112
#define SETTINGS_FIELD_W   288
#define SETTINGS_NUMBER_W  80
#define SETTINGS_SPIN_W    18
#define SETTINGS_ROW       24
#define SETTINGS_GAP       8
#define SETTINGS_BUTTON_W  80
#define SETTINGS_BUTTON_H  26
#define SETTINGS_DROP      320
#define SETTINGS_DARK      RGB(32, 32, 32)
#define SETTINGS_FIELD     RGB(56, 56, 56)

/* A setting's controls have the numbers from SETTINGS_ID(at, 0). */
#define SETTINGS_ID_APPLY  10
#define SETTINGS_ID_FIRST  100
#define SETTINGS_ID_EACH   16
#define SETTINGS_ID(at, part) (SETTINGS_ID_FIRST + (at) * SETTINGS_ID_EACH + (part))

typedef enum {
    SETTINGS_PART_LABEL,
    SETTINGS_PART_FIELD,
    SETTINGS_PART_SPIN,
    SETTINGS_PART_COLOR, /* The first of them. */
} win32_settings_part;

static HWND
Win32SettingsAdd(win32_settings *s, const WCHAR *type, const char *text, DWORD style, DWORD ex, int id)
{
    WCHAR wide[SETTING_TEXT_MAX];

    if (!Win32Utf8To16(text, wide, SETTING_TEXT_MAX)) {
        wide[0] = 0;
    }
    return CreateWindowExW(ex, type, wide, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, s->hwnd, (HMENU)(INT_PTR)id,
                           GetModuleHandleW(NULL), NULL);
}

static void
Win32SettingsShowNumber(win32_settings *s, int at, float number)
{
    char text[32];

    stbsp_snprintf(text, sizeof text, "%g", (double)number);
    SetDlgItemTextA(s->hwnd, SETTINGS_ID(at, SETTINGS_PART_FIELD), text);
}

/* The number in the field, or the last good one, within its limits. */
static float
Win32SettingsNumber(win32_settings *s, int at)
{
    const setting *one = &s->values.list[at];
    char text[64];
    float number;

    GetDlgItemTextA(s->hwnd, SETTINGS_ID(at, SETTINGS_PART_FIELD), text, sizeof text);
    for (char *c = text; *c; c++) {
        *c = *c == ',' ? '.' : *c; /* Some keyboards have only that. */
    }
    if (!StrParseFloat(StrTrim(StrCstr(text)), &number) || !isfinite(number)) {
        number = one->number;
    }
    return CLAMP(number, one->min, one->max);
}

static int CALLBACK
Win32SettingsFont(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM param)
{
    HWND list = (HWND)param;

    (void)tm;
    /* Names with an @ are for vertical text. A family comes once a script. */
    if ((type & TRUETYPE_FONTTYPE) && (lf->lfPitchAndFamily & 3) == FIXED_PITCH && lf->lfFaceName[0] != '@' &&
        SendMessageW(list, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)lf->lfFaceName) == CB_ERR) {
        SendMessageW(list, CB_ADDSTRING, 0, (LPARAM)lf->lfFaceName);
    }
    return 1;
}

/* Only fonts of fixed width are listed, but any can be typed. */
static void
Win32SettingsAddFont(win32_settings *s, const char *family, int id)
{
    HWND list = Win32SettingsAdd(s, L"COMBOBOX", "", CBS_DROPDOWN | CBS_SORT | CBS_AUTOHSCROLL | WS_VSCROLL | WS_TABSTOP, 0, id);
    LOGFONTW any = { .lfCharSet = DEFAULT_CHARSET };
    WCHAR wide[SETTING_TEXT_MAX];
    HDC dc = GetDC(NULL);

    EnumFontFamiliesExW(dc, &any, Win32SettingsFont, (LPARAM)list, 0);
    ReleaseDC(NULL, dc);
    if (Win32Utf8To16(family, wide, SETTING_TEXT_MAX)) {
        if (SendMessageW(list, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)wide) == CB_ERR) {
            SendMessageW(list, CB_ADDSTRING, 0, (LPARAM)wide);
        }
        SendMessageW(list, CB_SETCURSEL, (WPARAM)SendMessageW(list, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)wide), 0);
    }
}

/* The shell of that name, or of that command line, or NULL. */
static const win32_shell *
Win32SettingsShell(const char *text, bool by_name)
{
    char command[SETTING_TEXT_MAX];

    for (int i = 0; i < win32_shells_len; i++) {
        Win32ShellCommand(&win32_shells[i], command, sizeof command);
        if (!lstrcmpiA(text, by_name ? win32_shells[i].about.name : command)) {
            return &win32_shells[i];
        }
    }
    return NULL;
}

/* The shells here go by their names, others by their command line. */
static void
Win32SettingsAddShell(win32_settings *s, const char *command, int id)
{
    HWND list = Win32SettingsAdd(s, L"COMBOBOX", "", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL | WS_TABSTOP, 0, id);
    COMBOBOXINFO info = { .cbSize = sizeof info };
    const win32_shell *shell;
    WCHAR wide[SETTING_TEXT_MAX];

    Win32ShellsFind();
    for (int i = 0; i < win32_shells_len; i++) {
        if (Win32Utf8To16(win32_shells[i].about.name, wide, SETTING_TEXT_MAX)) {
            SendMessageW(list, CB_ADDSTRING, 0, (LPARAM)wide);
        }
    }
    if (GetComboBoxInfo(list, &info)) {
        SendMessageW(info.hwndItem, EM_SETCUEBANNER, TRUE, (LPARAM)L"Default"); /* TRUE: with the focus as well. */
    }
    shell = Win32SettingsShell(command, false);
    if (Win32Utf8To16(shell ? shell->about.name : command, wide, SETTING_TEXT_MAX)) {
        SetWindowTextW(list, wide);
    }
}

static void
Win32SettingsAddRow(win32_settings *s, int at)
{
    const setting *one = &s->values.list[at];
    int field = SETTINGS_ID(at, SETTINGS_PART_FIELD);
    HWND spin;

    Win32SettingsAdd(s, L"STATIC", one->label, SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX, 0, SETTINGS_ID(at, SETTINGS_PART_LABEL));
    switch (one->kind) {
    case SETTING_TEXT:
        Win32SettingsAdd(s, L"EDIT", one->text, ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, field);
        break;
    case SETTING_FONT:
        Win32SettingsAddFont(s, one->text, field);
        break;
    case SETTING_SHELL:
        Win32SettingsAddShell(s, one->text, field);
        break;
    case SETTING_NUMBER:
        Win32SettingsAdd(s, L"EDIT", "", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, field);
        Win32SettingsShowNumber(s, at, one->number);
        /* It only says which way: the numbers it can count are whole. */
        spin = Win32SettingsAdd(s, UPDOWN_CLASSW, "", UDS_ARROWKEYS, 0, SETTINGS_ID(at, SETTINGS_PART_SPIN));
        SendMessageW(spin, UDM_SETBUDDY, (WPARAM)GetDlgItem(s->hwnd, field), 0);
        SendMessageW(spin, UDM_SETRANGE32, 0, 100);
        SendMessageW(spin, UDM_SETPOS32, 0, 50);
        break;
    case SETTING_COLORS:
        assert(one->colors_len <= SETTING_COLORS_MAX); /* Their ids and places. */
        for (int i = 0; i < one->colors_len; i++) {
            Win32SettingsAdd(s, L"BUTTON", one->names ? one->names[i] : one->label, BS_OWNERDRAW | WS_TABSTOP, 0,
                             SETTINGS_ID(at, SETTINGS_PART_COLOR + i));
        }
        break;
    }
}

static bool
Win32SettingsIsList(const setting *one)
{
    return one->kind == SETTING_FONT || one->kind == SETTING_SHELL;
}

static void
Win32SettingsMove(win32_settings *s, int id, int x, int y, int width, int height, UINT dpi)
{
    HWND control = GetDlgItem(s->hwnd, id);
    int d = (int)dpi;

    if (control) {
        SetWindowPos(control, NULL, MulDiv(x, d, 96), MulDiv(y, d, 96), MulDiv(width, d, 96), MulDiv(height, d, 96),
                     SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessageW(control, WM_SETFONT, (WPARAM)s->font, TRUE);
    }
}

/* Lay the controls out for the scale. Returns the size of the window. */
static SIZE
Win32SettingsPlace(win32_settings *s, UINT dpi)
{
    static const int buttons[] = { SETTINGS_ID_APPLY, IDCANCEL, IDOK };
    HFONT old = s->font;
    int x = SETTINGS_MARGIN + SETTINGS_LABEL_W, y = SETTINGS_MARGIN, right = x + SETTINGS_FIELD_W;
    RECT r;

    s->font = Win32UiTextFont(dpi);
    for (int i = 0; i < s->values.len; i++) {
        const setting *one = &s->values.list[i];
        bool number = one->kind == SETTING_NUMBER, list = Win32SettingsIsList(one);
        int field = SETTINGS_ID(i, SETTINGS_PART_FIELD), each = (SETTINGS_FIELD_W + SETTINGS_GAP) / SETTING_COLORS_MAX;

        Win32SettingsMove(s, SETTINGS_ID(i, SETTINGS_PART_LABEL), SETTINGS_MARGIN, y, SETTINGS_LABEL_W, SETTINGS_ROW, dpi);
        /* A list's height is that of what drops down. */
        Win32SettingsMove(s, field, x, y, number ? SETTINGS_NUMBER_W : SETTINGS_FIELD_W, list ? SETTINGS_DROP : SETTINGS_ROW, dpi);
        Win32SettingsMove(s, SETTINGS_ID(i, SETTINGS_PART_SPIN), x + SETTINGS_NUMBER_W, y, SETTINGS_SPIN_W, SETTINGS_ROW, dpi);
        for (int c = 0; c < one->colors_len; c++) {
            Win32SettingsMove(s, SETTINGS_ID(i, SETTINGS_PART_COLOR + c), x + c * each, y, each - SETTINGS_GAP, SETTINGS_ROW, dpi);
        }
        if (list) {
            SendDlgItemMessageW(s->hwnd, field, CB_SETEDITSEL, 0, MAKELPARAM(-1, 0)); /* Resized, it selects its text. */
        }
        y += SETTINGS_ROW + SETTINGS_GAP;
    }
    y += SETTINGS_GAP;
    for (int i = 0; i < 3; i++) {
        Win32SettingsMove(s, buttons[i], right - SETTINGS_BUTTON_W - i * (SETTINGS_BUTTON_W + SETTINGS_GAP), y, SETTINGS_BUTTON_W,
                          SETTINGS_BUTTON_H, dpi);
    }
    DeleteObject(old);
    SetRect(&r, 0, 0, MulDiv(right + SETTINGS_MARGIN, (int)dpi, 96), MulDiv(y + SETTINGS_BUTTON_H + SETTINGS_MARGIN, (int)dpi, 96));
    AdjustWindowRectExForDpi(&r, (DWORD)GetWindowLongPtrW(s->hwnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongPtrW(s->hwnd, GWL_EXSTYLE), dpi);
    return (SIZE){ r.right - r.left, r.bottom - r.top };
}

static BOOL CALLBACK
Win32SettingsThemeOne(HWND control, LPARAM dark)
{
    WCHAR type[32] = L"";
    bool field;

    GetClassNameW(control, type, 32);
    field = !lstrcmpiW(type, L"Edit") || !lstrcmpiW(type, L"ComboBox");
    SetWindowTheme(control, dark ? field ? L"DarkMode_CFD" : L"DarkMode_Explorer" : NULL, NULL);
    return TRUE;
}

static void
Win32SettingsTheme(win32_settings *s)
{
    COMBOBOXINFO info = { .cbSize = sizeof info };

    s->dark = Win32FrameDark(s->hwnd);
    if (s->dark && !s->back) {
        s->back = CreateSolidBrush(SETTINGS_DARK);
        s->field = CreateSolidBrush(SETTINGS_FIELD);
    }
    EnumChildWindows(s->hwnd, Win32SettingsThemeOne, s->dark);
    for (int i = 0; i < s->values.len; i++) {
        HWND list = GetDlgItem(s->hwnd, SETTINGS_ID(i, SETTINGS_PART_FIELD));

        if (Win32SettingsIsList(&s->values.list[i]) && GetComboBoxInfo(list, &info)) {
            Win32SettingsThemeOne(info.hwndList, s->dark); /* A window by itself. */
        }
    }
    RedrawWindow(s->hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void
Win32SettingsDrawColor(const win32_settings *s, const DRAWITEMSTRUCT *item)
{
    int at = ((int)item->CtlID - SETTINGS_ID_FIRST) / SETTINGS_ID_EACH;
    int color = ((int)item->CtlID - SETTINGS_ID_FIRST) % SETTINGS_ID_EACH - SETTINGS_PART_COLOR;
    uint32_t rgb = s->values.list[at].colors[color];
    bool focus = (item->itemState & ODS_FOCUS) && !(item->itemState & ODS_NOFOCUSRECT);
    HBRUSH edge = GetSysColorBrush(focus ? COLOR_HIGHLIGHT : COLOR_GRAYTEXT);
    HBRUSH fill = CreateSolidBrush(RGB(rgb >> 16 & 0xFF, rgb >> 8 & 0xFF, rgb & 0xFF));
    RECT r = item->rcItem;

    assert(at >= 0 && at < s->values.len && color >= 0 && color < s->values.list[at].colors_len);
    for (int i = 0; i < (focus ? 2 : 1); i++) {
        FrameRect(item->hDC, &r, edge);
        InflateRect(&r, -1, -1);
    }
    FillRect(item->hDC, &r, fill);
    DeleteObject(fill);
}

static void
Win32SettingsChanged(win32_settings *s, bool changed)
{
    HWND apply = GetDlgItem(s->hwnd, SETTINGS_ID_APPLY);

    if (!changed && GetFocus() == apply) {
        SendMessageW(s->hwnd, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(s->hwnd, IDOK), TRUE); /* Disabled, it would keep the keys. */
    }
    EnableWindow(apply, changed);
}

/* Windows' own window for colors, which holds up the terminal while it is
   there, so that one has to wait as well. */
static void
Win32SettingsPickColor(win32_window *w, int at, int color)
{
    static COLORREF custom[16];
    win32_settings *s = &w->settings;
    uint32_t *rgb = &s->values.list[at].colors[color];
    CHOOSECOLORW choose = { .lStructSize = sizeof choose, .hwndOwner = s->hwnd, .lpCustColors = custom,
                            .rgbResult = RGB(*rgb >> 16 & 0xFF, *rgb >> 8 & 0xFF, *rgb & 0xFF),
                            .Flags = CC_ANYCOLOR | CC_FULLOPEN | CC_RGBINIT };
    win32_styles styles = Win32StylesOn();

    EnableWindow(w->hwnd, FALSE);
    if (ChooseColorW(&choose)) {
        *rgb = (uint32_t)GetRValue(choose.rgbResult) << 16 | (uint32_t)GetGValue(choose.rgbResult) << 8 | GetBValue(choose.rgbResult);
        InvalidateRect(GetDlgItem(s->hwnd, SETTINGS_ID(at, SETTINGS_PART_COLOR + color)), NULL, FALSE);
        Win32SettingsChanged(s, true);
    }
    EnableWindow(w->hwnd, TRUE);
    Win32StylesOff(styles);
}

static void
Win32SettingsApply(win32_window *w)
{
    win32_settings *s = &w->settings;
    WCHAR text[SETTING_TEXT_MAX];
    char narrow[SETTING_TEXT_MAX];

    for (int i = 0; i < s->values.len; i++) {
        setting *one = &s->values.list[i];

        if (one->kind == SETTING_NUMBER) {
            one->number = Win32SettingsNumber(s, i);
            Win32SettingsShowNumber(s, i, one->number);
        } else if (one->kind != SETTING_COLORS) {
            GetDlgItemTextW(s->hwnd, SETTINGS_ID(i, SETTINGS_PART_FIELD), text, SETTING_TEXT_MAX);
            if (Win32Utf16To8(text, -1, narrow, sizeof narrow)) { /* Else it is too long: keep what there was. */
                const win32_shell *shell = one->kind == SETTING_SHELL ? Win32SettingsShell(narrow, true) : NULL;

                if (shell) {
                    Win32ShellCommand(shell, one->text, sizeof one->text);
                } else {
                    memcpy(one->text, narrow, sizeof narrow);
                }
            }
        }
    }
    Win32SettingsChanged(s, false);
    Win32Push(w, (event){ .kind = EVENT_SETTINGS_APPLY, .settings = &s->values });
}

static void
Win32SettingsClose(win32_settings *s)
{
    if (s->hwnd) {
        DestroyWindow(s->hwnd);
    }
    DeleteObject(s->font);
    DeleteObject(s->back);
    DeleteObject(s->field);
    s->hwnd = NULL; /* The values stay, for an event that may be on its way. */
    s->font = NULL;
    s->back = s->field = NULL;
}

static void
Win32SettingsCommand(win32_window *w, int id, int code)
{
    win32_settings *s = &w->settings;
    int at = (id - SETTINGS_ID_FIRST) / SETTINGS_ID_EACH, part = (id - SETTINGS_ID_FIRST) % SETTINGS_ID_EACH;

    if (id == IDOK || id == SETTINGS_ID_APPLY) {
        Win32SettingsApply(w);
    }
    if (id == IDOK || id == IDCANCEL) {
        Win32SettingsClose(s);
        return;
    }
    if (id < SETTINGS_ID_FIRST || at >= s->values.len) {
        return;
    }
    if (part >= SETTINGS_PART_COLOR) {
        if (code == BN_CLICKED) {
            Win32SettingsPickColor(w, at, part - SETTINGS_PART_COLOR);
        }
    } else if (Win32SettingsIsList(&s->values.list[at]) ? code == CBN_EDITCHANGE || code == CBN_SELCHANGE : code == EN_CHANGE) {
        Win32SettingsChanged(s, true);
    }
}

static void
Win32SettingsInit(win32_settings *s)
{
    SetDialogDpiChangeBehavior(s->hwnd, DDC_DISABLE_ALL, DDC_DISABLE_ALL); /* Win32SettingsPlace does it. */
    SetWindowTextW(s->hwnd, L"Settings");
    for (int i = 0; i < s->values.len; i++) {
        Win32SettingsAddRow(s, i);
    }
    Win32SettingsAdd(s, L"BUTTON", "OK", BS_DEFPUSHBUTTON | WS_TABSTOP, 0, IDOK);
    Win32SettingsAdd(s, L"BUTTON", "Cancel", BS_PUSHBUTTON | WS_TABSTOP, 0, IDCANCEL);
    Win32SettingsAdd(s, L"BUTTON", "Apply", BS_PUSHBUTTON | WS_TABSTOP | WS_DISABLED, 0, SETTINGS_ID_APPLY);
    Win32SettingsTheme(s);
}

static INT_PTR CALLBACK
Win32SettingsProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    win32_window *w;
    win32_settings *s;

    if (msg == WM_INITDIALOG) {
        w = (win32_window *)lparam;
        w->settings.hwnd = hwnd;
        SetWindowLongPtrW(hwnd, DWLP_USER, lparam);
        Win32SettingsInit(&w->settings);
        return FALSE;
    }
    w = (win32_window *)GetWindowLongPtrW(hwnd, DWLP_USER);
    if (!w) {
        return FALSE;
    }
    s = &w->settings;
    switch (msg) {
    case WM_COMMAND:
        Win32SettingsCommand(w, LOWORD(wparam), HIWORD(wparam));
        return TRUE;
    case WM_NOTIFY: {
        const NMUPDOWN *spin = (const NMUPDOWN *)lparam;
        int at = ((int)spin->hdr.idFrom - SETTINGS_ID_FIRST) / SETTINGS_ID_EACH;

        if (spin->hdr.code != UDN_DELTAPOS) {
            return FALSE;
        }
        assert(at >= 0 && at < s->values.len);
        Win32SettingsShowNumber(s, at, Win32SettingsNumber(s, at) + (float)spin->iDelta * s->values.list[at].step);
        Win32SettingsShowNumber(s, at, Win32SettingsNumber(s, at)); /* Back within the limits. */
        SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, TRUE);              /* The spin itself stays in the middle. */
        return TRUE;
    }
    case WM_DRAWITEM:
        Win32SettingsDrawColor(s, (const DRAWITEMSTRUCT *)lparam);
        return TRUE;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        bool field = msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX;

        if (!s->dark) {
            return FALSE;
        }
        SetTextColor((HDC)wparam, RGB(255, 255, 255));
        SetBkColor((HDC)wparam, field ? SETTINGS_FIELD : SETTINGS_DARK);
        return (INT_PTR)(field ? s->field : s->back);
    }
    case WM_SETTINGCHANGE:
        Win32SettingsTheme(s);
        return FALSE;
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)lparam;
        SIZE size = Win32SettingsPlace(s, LOWORD(wparam));

        SetWindowPos(hwnd, NULL, r->left, r->top, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
        return TRUE;
    }
    default:
        return FALSE;
    }
}

static bool
PlatformWindowOpenSettings(window *w, const settings *s)
{
    /* An empty dialog: no menu, class or title follow. */
    struct {
        DLGTEMPLATE dialog;
        WORD        rest[3];
    } empty = { .dialog = { .style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME } };
    win32_window *ww = w->native;
    win32_styles styles;
    RECT r;
    SIZE size;
    HWND hwnd;

    assert(ww);
    assert(s->len >= 0 && s->len <= SETTINGS_MAX);
    if (ww->settings.hwnd) {
        SetActiveWindow(ww->settings.hwnd);
        return false;
    }
    ww->settings.values = *s;
    styles = Win32StylesOn();
    hwnd = CreateDialogIndirectParamW(GetModuleHandleW(NULL), &empty.dialog, ww->hwnd, Win32SettingsProc, (LPARAM)ww);
    Win32StylesOff(styles);
    if (!hwnd) {
        return false;
    }
    size = Win32SettingsPlace(&ww->settings, GetDpiForWindow(hwnd));
    GetWindowRect(ww->hwnd, &r);
    SetWindowPos(hwnd, NULL, (r.left + r.right - size.cx) / 2, (r.top + r.bottom - size.cy) / 2, size.cx, size.cy,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(hwnd, DM_REPOSITION, 0, 0); /* All of it on the screen. */
    ShowWindow(hwnd, SW_SHOW);
    SendMessageW(hwnd, WM_NEXTDLGCTL, (WPARAM)GetNextDlgTabItem(hwnd, NULL, FALSE), TRUE);
    return true;
}
