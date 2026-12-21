static input_modes
InputModesOf(const vt_state *vt)
{
    return (input_modes){
        .app_cursor = vt->flags.app_cursor,
        .kitty = VtKittyKeyboard(vt),
        .modify_other_keys = vt->modify_other_keys,
        .bracket_paste = vt->flags.bracket_paste,
        .mouse_sgr = vt->flags.mouse_sgr,
        .mouse_pixels = vt->flags.mouse_pixels,
        .mouse_urxvt = vt->flags.mouse_urxvt,
        .cols = vt->cols,
        .rows = vt->rows,
    };
}

static button
InputButtonOf(mouse_button b)
{
    switch (b) {
    case MOUSE_BUTTON_LEFT:
        return BUTTON_LEFT;
    case MOUSE_BUTTON_MIDDLE:
        return BUTTON_MIDDLE;
    case MOUSE_BUTTON_RIGHT:
        return BUTTON_RIGHT;
    default:
        return BUTTON_NONE;
    }
}

static uint8_t
InputModNumber(key_mod mods)
{
    return (uint8_t)(1 + (mods.shift ? 1 : 0) + (mods.alt ? 2 : 0) + (mods.ctrl ? 4 : 0) + (mods.super ? 8 : 0));
}

static bool
InputOnlyAlt(key_mod mods)
{
    return mods.alt && !mods.ctrl && !mods.super && !mods.shift;
}

static str
InputFmt(char buf[INPUT_BUF], const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(buf, INPUT_BUF, fmt, ap);
    va_end(ap);
    return n > 0 && n < INPUT_BUF ? (str){ buf, (size_t)n } : (str){ "", 0 };
}

static str
InputBytes(char buf[INPUT_BUF], const char *bytes, size_t n)
{
    memcpy(buf, bytes, n);
    return (str){ buf, n };
}

static uint32_t
InputUnicodeOf(uint32_t cp)
{
    return cp >= 'A' && cp <= 'Z' ? cp + 32 : cp;
}

static str
InputCsi(char buf[INPUT_BUF], uint16_t n, uint8_t mod, char final)
{
    bool numbered = final == 'u' || final == '~';

    if (mod > 1) {
        return n == 1 && !numbered ? InputFmt(buf, "\x1b[1;%u%c", mod, final) : InputFmt(buf, "\x1b[%u;%u%c", n, mod, final);
    }
    return numbered ? InputFmt(buf, "\x1b[%u%c", n, final) : InputFmt(buf, "\x1b[%c", final);
}

static str
InputKitty(key_code code, uint8_t mod, uint32_t cp, char buf[INPUT_BUF])
{
    static const struct {
        uint16_t n;
        char     final;
    } named[] = {
        [KEY_ESCAPE] = { 27, 'u' },     [KEY_ENTER] = { 13, 'u' },     [KEY_TAB] = { 9, 'u' },        [KEY_BACKSPACE] = { 127, 'u' },
        [KEY_SPACE] = { 32, 'u' },      [KEY_INSERT] = { 2, '~' },     [KEY_DELETE] = { 3, '~' },     [KEY_PAGE_UP] = { 5, '~' },
        [KEY_PAGE_DOWN] = { 6, '~' },   [KEY_HOME] = { 1, 'H' },       [KEY_END] = { 1, 'F' },        [KEY_ARROW_UP] = { 1, 'A' },
        [KEY_ARROW_DOWN] = { 1, 'B' },  [KEY_ARROW_RIGHT] = { 1, 'C' }, [KEY_ARROW_LEFT] = { 1, 'D' }, [KEY_F1] = { 1, 'P' },
        [KEY_F2] = { 1, 'Q' },          [KEY_F3] = { 1, 'R' },         [KEY_F4] = { 1, 'S' },         [KEY_F5] = { 15, '~' },
        [KEY_F6] = { 17, '~' },         [KEY_F7] = { 18, '~' },        [KEY_F8] = { 19, '~' },        [KEY_F9] = { 20, '~' },
        [KEY_F10] = { 21, '~' },        [KEY_F11] = { 23, '~' },       [KEY_F12] = { 24, '~' },
    };
    uint32_t n;

    if (code < KEY_UNKNOWN) {
        return InputCsi(buf, named[code].n, mod, named[code].final);
    }
    n = InputUnicodeOf(cp);
    if (n == 0 || n > 0xffff) {
        return (str){ "", 0 };
    }
    return InputCsi(buf, (uint16_t)n, mod, 'u');
}

static str
InputMok(char buf[INPUT_BUF], uint32_t code, uint8_t mod)
{
    return InputFmt(buf, "\x1b[27;%u;%u~", mod, code);
}

static str
InputCursor(char buf[INPUT_BUF], char final, uint8_t mod, bool app_cursor)
{
    if (mod > 1) {
        return InputFmt(buf, "\x1b[1;%u%c", mod, final);
    }
    return InputBytes(buf, (char[]){ 0x1b, app_cursor ? 'O' : '[', final }, 3);
}

static str
InputTilde(char buf[INPUT_BUF], uint16_t n, uint8_t mod)
{
    return mod > 1 ? InputFmt(buf, "\x1b[%u;%u~", n, mod) : InputFmt(buf, "\x1b[%u~", n);
}

static str
InputSs3(char buf[INPUT_BUF], char final, uint8_t mod)
{
    return mod > 1 ? InputFmt(buf, "\x1b[1;%u%c", mod, final) : InputBytes(buf, (char[]){ 0x1b, 'O', final }, 3);
}

static str
InputChar(key_mod mods, uint8_t m, uint8_t mok, uint32_t cp, char buf[INPUT_BUF])
{
    uint32_t n = InputUnicodeOf(cp), n16 = n < 0xffff ? n : 0xffff;
    char c;

    if (n == 0) {
        return (str){ "", 0 };
    }
    if (n > 0xff) {
        return m > 1 && mok >= 1 ? InputMok(buf, n16, m) : (str){ "", 0 };
    }
    c = (char)n;
    if (mods.shift && c >= 'a' && c <= 'z') {
        c -= 32;
    }
    if ((mods.super && mok >= 1) || (mods.ctrl && mods.alt && mok >= 1)) {
        return InputMok(buf, n16, m);
    }
    if (mods.ctrl && !mods.alt && !mods.super) {
        if (c == ' ') {
            return InputBytes(buf, "\0", 1);
        }
        if (c == '?') {
            return InputBytes(buf, "\x7f", 1);
        }
        if (mok >= 2) {
            return InputMok(buf, n16, m);
        }
        if ((c >= '@' && c <= '_') || (c >= 'a' && c <= 'z')) {
            return InputBytes(buf, (char[]){ (char)(c & 0x1f) }, 1);
        }
        return mok >= 1 ? InputMok(buf, n16, m) : (str){ "", 0 };
    }
    if (mods.alt && !mods.ctrl && !mods.super) {
        return InputBytes(buf, (char[]){ 0x1b, c }, 2);
    }
    if (m > 1 && mok >= 1) {
        return InputMok(buf, n16, m);
    }
    return InputBytes(buf, &c, 1);
}

static str
InputLegacy(key_code code, key_mod mods, uint8_t m, bool app_cursor, uint8_t mok, uint32_t cp, char buf[INPUT_BUF])
{
    bool any = m > 1;

    switch (code) {
    case KEY_ENTER:
        if (!any) {
            return STR("\r");
        }
        if (InputOnlyAlt(mods)) {
            return STR("\x1b\r");
        }
        return mok >= 1 ? InputMok(buf, 13, m) : STR("\r");
    case KEY_TAB:
        if (!any) {
            return STR("\t");
        }
        if (mods.shift && m == 2) {
            return STR("\x1b[Z");
        }
        if (mok >= 1) {
            return InputMok(buf, 9, m);
        }
        return mods.shift ? STR("\x1b[Z") : STR("\t");
    case KEY_ESCAPE:
        return any && mok >= 1 ? InputMok(buf, 27, m) : STR("\x1b");
    case KEY_BACKSPACE:
        if (mods.ctrl && !mods.alt && !mods.super) {
            return STR("\x08");
        }
        if (InputOnlyAlt(mods)) {
            return STR("\x1b\x7f");
        }
        if (m == 2 && mok < 2) {
            return STR("\x7f");
        }
        return any && mok >= 1 ? InputMok(buf, 127, m) : STR("\x7f");
    case KEY_SPACE:
        if (!any) {
            return STR(" ");
        }
        if (mods.ctrl && !mods.alt && !mods.super) {
            return InputBytes(buf, "\0", 1);
        }
        if (InputOnlyAlt(mods)) {
            return STR("\x1b ");
        }
        return mok >= 1 ? InputMok(buf, 32, m) : STR(" ");
    case KEY_ARROW_UP:
        return InputCursor(buf, 'A', m, app_cursor);
    case KEY_ARROW_DOWN:
        return InputCursor(buf, 'B', m, app_cursor);
    case KEY_ARROW_RIGHT:
        return InputCursor(buf, 'C', m, app_cursor);
    case KEY_ARROW_LEFT:
        return InputCursor(buf, 'D', m, app_cursor);
    case KEY_HOME:
        return InputCursor(buf, 'H', m, app_cursor);
    case KEY_END:
        return InputCursor(buf, 'F', m, app_cursor);
    case KEY_INSERT:
        return InputTilde(buf, 2, m);
    case KEY_DELETE:
        return InputTilde(buf, 3, m);
    case KEY_PAGE_UP:
        return InputTilde(buf, 5, m);
    case KEY_PAGE_DOWN:
        return InputTilde(buf, 6, m);
    case KEY_F1:
        return InputSs3(buf, 'P', m);
    case KEY_F2:
        return InputSs3(buf, 'Q', m);
    case KEY_F3:
        return InputSs3(buf, 'R', m);
    case KEY_F4:
        return InputSs3(buf, 'S', m);
    case KEY_F5:
        return InputTilde(buf, 15, m);
    case KEY_F6:
        return InputTilde(buf, 17, m);
    case KEY_F7:
        return InputTilde(buf, 18, m);
    case KEY_F8:
        return InputTilde(buf, 19, m);
    case KEY_F9:
        return InputTilde(buf, 20, m);
    case KEY_F10:
        return InputTilde(buf, 21, m);
    case KEY_F11:
        return InputTilde(buf, 23, m);
    case KEY_F12:
        return InputTilde(buf, 24, m);
    default:
        return InputChar(mods, m, mok, cp, buf);
    }
}

static str
InputKey(key_code code, key_mod mods, input_modes modes, uint32_t cp, char buf[INPUT_BUF])
{
    uint8_t m = InputModNumber(mods);
    bool kitty = modes.kitty != 0 &&
                 ((modes.kitty & KITTY_KEYS_ALL_KEYS) || ((modes.kitty & KITTY_KEYS_DISAMBIGUATE) && (code == KEY_ESCAPE || m > 1)));

    if (kitty) {
        return InputKitty(code, m, cp, buf);
    }
    return InputLegacy(code, mods, m, modes.app_cursor, modes.modify_other_keys, cp, buf);
}

static void
InputText(void *ctx, void (*out)(void *ctx, str bytes), str bytes, input_modes modes)
{
    size_t i = 0;

    if (!(modes.kitty & KITTY_KEYS_ALL_KEYS)) {
        out(ctx, bytes);
        return;
    }
    while (i < bytes.len) {
        char buf[INPUT_BUF];
        uint32_t cp;

        if ((uint8_t)bytes.ptr[i] < 0x80) {
            cp = (uint8_t)bytes.ptr[i++];
        } else if (!SimdUtf8DecodeStep(bytes, &i, &cp)) {
            continue;
        }
        out(ctx, InputFmt(buf, "\x1b[%uu", cp));
    }
}

static uint16_t
InputMouseCell(int32_t px, uint32_t cell, uint16_t max_cells)
{
    uint32_t c;

    if (cell == 0 || px < 0) {
        return 1;
    }
    c = (uint32_t)px / cell + 1;
    return (uint16_t)(c < max_cells ? c : max_cells);
}

static str
InputMouse(input_modes modes, mouse_report r, uint32_t ox, uint32_t oy, uint32_t cell_w, uint32_t cell_h, char buf[INPUT_BUF])
{
    static const uint16_t codes[] = { [BUTTON_LEFT] = 0,      [BUTTON_MIDDLE] = 1,     [BUTTON_RIGHT] = 2,
                                      [BUTTON_NONE] = 3,      [BUTTON_WHEEL_UP] = 64, [BUTTON_WHEEL_DOWN] = 65 };
    uint16_t btn = codes[r.button], col, row;
    int32_t rel_x = r.x - (int32_t)ox, rel_y = r.y - (int32_t)oy;
    bool active = r.press || r.motion;
    char final = (modes.mouse_sgr || modes.mouse_pixels) && !active ? 'm' : 'M';

    btn += (r.mods.shift ? 4 : 0) + (r.mods.alt ? 8 : 0) + (r.mods.ctrl ? 16 : 0) + (r.motion ? 32 : 0);
    if (modes.mouse_pixels) {
        return InputFmt(buf, "\x1b[<%u;%d;%d%c", btn, rel_x + 1 > 1 ? rel_x + 1 : 1, rel_y + 1 > 1 ? rel_y + 1 : 1, final);
    }
    col = InputMouseCell(rel_x, cell_w, modes.cols);
    row = InputMouseCell(rel_y, cell_h, modes.rows);
    if (modes.mouse_sgr) {
        return InputFmt(buf, "\x1b[<%u;%u;%u%c", btn, col, row, final);
    }
    if (modes.mouse_urxvt) {
        return InputFmt(buf, "\x1b[%u;%u;%uM", 32u + (active ? btn : 3u), col, row);
    }
    if (col > 223 || row > 223) {
        return (str){ "", 0 };
    }
    btn = active ? btn : 3;
    return InputBytes(buf, (char[]){ 0x1b, '[', 'M', (char)(btn + 32 < 255 ? btn + 32 : 255), (char)(col + 32), (char)(row + 32) }, 6);
}

static void
InputPaste(void *ctx, void (*out)(void *ctx, str bytes), str raw, input_modes modes)
{
    char buf[4096];
    size_t n = 0;
    bool cr = false;

    if (modes.bracket_paste) {
        out(ctx, STR("\x1b[200~"));
    }
    for (size_t i = 0; i < raw.len; i++) {
        uint8_t b = (uint8_t)raw.ptr[i];

        if ((b < 0x20 && b != '\n' && b != '\r' && b != '\t') || b == 0x7f) {
            continue;
        }
        if (b == '\n') {
            if (cr) {
                continue;
            }
            b = '\r';
        }
        if (n == sizeof buf) {
            out(ctx, (str){ buf, n });
            n = 0;
        }
        buf[n++] = (char)b;
        cr = b == '\r';
    }
    if (n) {
        out(ctx, (str){ buf, n });
    }
    if (modes.bracket_paste) {
        out(ctx, STR("\x1b[201~"));
    }
}
