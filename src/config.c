#include "config.h"

#include <assert.h>
#include <math.h>
#include <string.h>

static const char *const config_ansi_names[8] = { "black", "red", "green", "yellow", "blue", "magenta", "cyan", "white" };

static str
ConfigFontFamilyName(const font_family *f)
{
    return (str){ f->name, f->len };
}

static void
ConfigDefault(config *c)
{
    memset(c, 0, sizeof *c);
    GridColorSchemeDefault(&c->scheme);
    c->pad_px = 14;
    c->scrollback = VT_DEFAULT_SCROLLBACK;
}

/* Split the shell's command line at spaces outside of quotes. Backslashes are
   as they are, for paths. A lone path to a file may have spaces unquoted.
   False without a shell. */
static bool
ConfigShell(const config *c, config_shell *out)
{
    str s = StrTrim(StrCstr(c->shell));
    char *to = out->text;
    int n = 0;

    if (!s.len) {
        return false;
    }
    if (StrContains(s, ' ') && StrToCstr(s, out->text, sizeof out->text) && PlatformFileExists(out->text)) {
        out->argv[0] = out->text;
        out->argv[1] = NULL;
        return true;
    }
    for (size_t i = 0; i < s.len;) {
        char quote = 0;

        if (s.ptr[i] == ' ' || s.ptr[i] == '\t') {
            i++;
            continue;
        }
        assert(n < CONFIG_SHELL_ARGS - 1);
        out->argv[n++] = to;
        for (; i < s.len && (quote || (s.ptr[i] != ' ' && s.ptr[i] != '\t')); i++) {
            if (quote ? s.ptr[i] == quote : s.ptr[i] == '"' || s.ptr[i] == '\'') {
                quote = quote ? 0 : s.ptr[i];
            } else {
                *to++ = s.ptr[i];
            }
        }
        *to++ = 0;
    }
    out->argv[n] = NULL;
    return true;
}

static bool
ConfigFamily(const config *c, str *out)
{
    if (!c->font_family.len) {
        return false;
    }
    *out = ConfigFontFamilyName(&c->font_family);
    return true;
}

static font_request
ConfigFonts(const config *c, str names[CONFIG_MAX_FONT_FALLBACKS + 1])
{
    font_request r = { .fallbacks = names, .fallbacks_len = c->font_fallbacks_len };

    assert(c->font_fallbacks_len <= CONFIG_MAX_FONT_FALLBACKS);
    for (size_t i = 0; i < c->font_fallbacks_len; i++) {
        names[i] = ConfigFontFamilyName(&c->font_fallbacks[i]);
    }
    if (ConfigFamily(c, &names[CONFIG_MAX_FONT_FALLBACKS])) {
        r.family = &names[CONFIG_MAX_FONT_FALLBACKS];
    }
    return r;
}

static bool
ConfigFamilyInit(str value, font_family *out)
{
    if (value.len > CONFIG_MAX_FONT_FAMILY || memchr(value.ptr, 0, value.len)) {
        return false;
    }
    memcpy(out->name, value.ptr, value.len);
    out->len = (uint8_t)value.len;
    return true;
}

static inline bool
ConfigAt(const config_parser *p, char c)
{
    return p->i < p->src.len && p->src.ptr[p->i] == c;
}

static inline bool
ConfigAtQuote(const config_parser *p)
{
    return ConfigAt(p, '"') || ConfigAt(p, '\'');
}

static void
ConfigSkipSpaces(config_parser *p)
{
    while (ConfigAt(p, ' ') || ConfigAt(p, '\t')) {
        p->i++;
    }
}

static void
ConfigSkipComment(config_parser *p)
{
    while (p->i < p->src.len && p->src.ptr[p->i] != '\n') {
        p->i++;
    }
}

static void
ConfigSkipSpaceComments(config_parser *p)
{
    while (p->i < p->src.len) {
        char c = p->src.ptr[p->i];

        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            p->i++;
        } else if (c == '#') {
            ConfigSkipComment(p);
        } else {
            break;
        }
    }
}

static bool
ConfigExpectEol(config_parser *p)
{
    ConfigSkipSpaces(p);
    if (ConfigAt(p, '#')) {
        ConfigSkipComment(p);
    }
    if (p->i >= p->src.len) {
        return true;
    }
    if (ConfigAt(p, '\n')) {
        p->i++;
        return true;
    }
    if (ConfigAt(p, '\r')) {
        p->i++;
        if (ConfigAt(p, '\n')) {
            p->i++;
        }
        return true;
    }
    return false;
}

static inline bool
ConfigIsBare(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

static bool
ConfigSkipString(config_parser *p, bool allow_multiline)
{
    char quote;
    bool multiline;

    if (!ConfigAtQuote(p)) {
        return false;
    }
    quote = p->src.ptr[p->i++];
    multiline = p->i + 1 < p->src.len && p->src.ptr[p->i] == quote && p->src.ptr[p->i + 1] == quote;
    if (multiline) {
        if (!allow_multiline) {
            return false;
        }
        p->i += 2;
    }
    while (p->i < p->src.len) {
        char c = p->src.ptr[p->i];

        if (c == quote) {
            size_t start = p->i;

            if (!multiline) {
                p->i++;
                return true;
            }
            while (ConfigAt(p, quote)) {
                p->i++;
            }
            if (p->i - start >= 3) {
                return true;
            }
            continue;
        }
        if (c == '\\' && quote == '"') {
            p->i++;
            if (p->i >= p->src.len || (!multiline && (p->src.ptr[p->i] == '\n' || p->src.ptr[p->i] == '\r'))) {
                return false;
            }
        } else if (!multiline && (c == '\n' || c == '\r')) {
            return false;
        }
        p->i++;
    }
    return false;
}

static bool
ConfigParseBare(config_parser *p)
{
    if (p->i >= p->src.len || !ConfigIsBare(p->src.ptr[p->i])) {
        return false;
    }
    while (p->i < p->src.len && ConfigIsBare(p->src.ptr[p->i])) {
        p->i++;
    }
    return true;
}

static bool
ConfigParseKey(config_parser *p, str *out)
{
    size_t start = p->i;

    for (;;) {
        if (ConfigAtQuote(p) ? !ConfigSkipString(p, false) : !ConfigParseBare(p)) {
            return false;
        }
        ConfigSkipSpaces(p);
        if (!ConfigAt(p, '.')) {
            break;
        }
        p->i++;
        ConfigSkipSpaces(p);
    }
    *out = StrTrimSet(StrSlice(p->src, start, p->i), STR(" \t"));
    return true;
}

static bool
ConfigAppend(config_parser *p, size_t *n, const char *bytes, size_t len)
{
    if (len > sizeof p->string_buf - *n) {
        return false;
    }
    memcpy(p->string_buf + *n, bytes, len);
    *n += len;
    return true;
}

static bool
ConfigParseString(config_parser *p, str *out)
{
    size_t start = p->i, n = 0, i = 0;
    str raw;

    if (!ConfigSkipString(p, false)) {
        return false;
    }
    raw = StrSlice(p->src, start + 1, p->i - 1);
    if (p->src.ptr[start] == '\'' || !StrContains(raw, '\\')) {
        *out = raw;
        return true;
    }
    while (i < raw.len) {
        char escaped, utf8[4];

        if (raw.ptr[i] != '\\') {
            if (!ConfigAppend(p, &n, raw.ptr + i, 1)) {
                return false;
            }
            i++;
            continue;
        }
        i++;
        assert(i < raw.len); /* ConfigSkipString takes a backslash with what it escapes. */
        switch (raw.ptr[i]) {
        case 'b': escaped = 0x08; break;
        case 't': escaped = '\t'; break;
        case 'n': escaped = '\n'; break;
        case 'f': escaped = 0x0c; break;
        case 'r': escaped = '\r'; break;
        case '"': escaped = '"'; break;
        case '\\': escaped = '\\'; break;
        case 'u':
        case 'U': {
            size_t digits = raw.ptr[i] == 'u' ? 4 : 8, len;
            uint32_t cp = 0;

            i++;
            if (raw.len - i < digits) {
                return false;
            }
            for (size_t k = 0; k < digits; k++) {
                int d = StrDigit(raw.ptr[i + k], 16);

                if (d < 0) {
                    return false;
                }
                cp = cp << 4 | (uint32_t)d;
            }
            if (cp > 0x10FFFF || !(len = UnicodeUtf8Encode(cp, utf8)) || !ConfigAppend(p, &n, utf8, len)) {
                return false;
            }
            i += digits;
            continue;
        }
        default: return false;
        }
        if (!ConfigAppend(p, &n, &escaped, 1)) {
            return false;
        }
        i++;
    }
    *out = (str){ p->string_buf, n };
    return true;
}

static bool
ConfigScalar(config_parser *p, str *out)
{
    size_t start = p->i;

    while (p->i < p->src.len) {
        char c = p->src.ptr[p->i];

        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '#' || c == ',' || c == ']' || c == '}') {
            break;
        }
        p->i++;
    }
    if (p->i == start) {
        return false;
    }
    *out = StrSlice(p->src, start, p->i);
    return true;
}

static bool
ConfigParseInteger(config_parser *p, uint32_t *out)
{
    uint64_t v;
    str digits;

    if (!ConfigScalar(p, &digits)) {
        return false;
    }
    if (digits.ptr[0] == '+') {
        digits = StrDrop(digits, 1);
    }
    if (!digits.len) {
        return false;
    }
    for (size_t i = 0; i < digits.len; i++) {
        char c = digits.ptr[i];

        if (c >= '0' && c <= '9') {
            continue;
        }
        if (c != '_' || !i || i + 1 == digits.len || StrDigit(digits.ptr[i - 1], 10) < 0 || StrDigit(digits.ptr[i + 1], 10) < 0) {
            return false;
        }
    }
    if (!StrParseInt(digits, 10, UINT32_MAX, &v)) {
        return false;
    }
    *out = (uint32_t)v;
    return true;
}

static bool
ConfigParseNumber(config_parser *p, float *out)
{
    str value;

    return ConfigScalar(p, &value) && StrParseFloat(value, out) && isfinite(*out);
}

static bool
ConfigSkipBracketed(config_parser *p)
{
    char closes[64];
    size_t depth = 1;

    assert(ConfigAt(p, '{') || ConfigAt(p, '['));
    closes[0] = p->src.ptr[p->i] == '{' ? '}' : ']';
    p->i++;
    while (p->i < p->src.len && depth) {
        char c = p->src.ptr[p->i];

        if (c == '"' || c == '\'') {
            if (!ConfigSkipString(p, true)) {
                return false;
            }
            continue;
        }
        if (c == '#') {
            ConfigSkipComment(p);
            continue;
        }
        if (c == '{' || c == '[') {
            if (depth == sizeof closes) {
                return false;
            }
            closes[depth++] = c == '{' ? '}' : ']';
        } else if (c == '}' || c == ']') {
            if (c != closes[depth - 1]) {
                return false;
            }
            depth--;
        }
        p->i++;
    }
    return !depth;
}

static bool
ConfigSkipValue(config_parser *p)
{
    size_t start = p->i;

    if (p->i >= p->src.len) {
        return false;
    }
    if (ConfigAtQuote(p)) {
        return ConfigSkipString(p, true);
    }
    if (ConfigAt(p, '{') || ConfigAt(p, '[')) {
        return ConfigSkipBracketed(p);
    }
    while (p->i < p->src.len) {
        char c = p->src.ptr[p->i];

        if (c == '\r' || c == '\n' || c == '#' || c == ',' || c == ']' || c == '}') {
            break;
        }
        p->i++;
    }
    return StrTrimSet(StrSlice(p->src, start, p->i), STR(" \t")).len > 0;
}

static bool
ConfigIsGeneral(str table)
{
    return StrEq(table, STR("general"));
}

static bool
ConfigIsFontTable(str table)
{
    return StrEq(table, STR("font")) || StrEq(table, STR("fonts"));
}

static bool
ConfigIsPadKey(str key)
{
    return StrEq(key, STR("pad")) || StrEq(key, STR("padding")) || StrEq(key, STR("padding.x")) || StrEq(key, STR("padding.y"));
}

static bool
ConfigIsFontFamilyKey(str key)
{
    return StrEq(key, STR("family")) || StrEq(key, STR("font")) || StrEq(key, STR("font_family")) || StrEq(key, STR("font-family"));
}

static bool
ConfigIsFontSizeKey(str key)
{
    return StrEq(key, STR("size")) || StrEq(key, STR("font_size")) || StrEq(key, STR("font-size"));
}

static int
ConfigAnsiIndex(str key)
{
    for (int i = 0; i < 8; i++) {
        if (StrEq(key, StrCstr(config_ansi_names[i]))) {
            return i;
        }
    }
    return -1;
}

static bool
ConfigIsMetaTable(str table)
{
    return !table.len || ConfigIsGeneral(table) || StrEq(table, STR("colors")) || StrEq(table, STR("colors.primary")) ||
           StrEq(table, STR("primary")) || StrEq(table, STR("colors.cursor")) || StrEq(table, STR("cursor"));
}

static config_slot
ConfigColorSlot(str table, str key)
{
    config_slot none = { CONFIG_SLOT_NONE, 0 };
    int ansi = ConfigAnsiIndex(key);

    if (StrEq(table, STR("normal")) || StrEq(table, STR("colors.normal"))) {
        return ansi < 0 ? none : (config_slot){ CONFIG_SLOT_PALETTE, (uint8_t)ansi };
    }
    if (StrEq(table, STR("bright")) || StrEq(table, STR("colors.bright"))) {
        return ansi < 0 ? none : (config_slot){ CONFIG_SLOT_PALETTE, (uint8_t)(8 + ansi) };
    }
    if (!ConfigIsMetaTable(table)) {
        return none;
    }
    if (StrEq(key, STR("foreground")) || StrEq(key, STR("fg"))) {
        return (config_slot){ CONFIG_SLOT_FG, 0 };
    }
    if (StrEq(key, STR("background")) || StrEq(key, STR("bg"))) {
        return (config_slot){ CONFIG_SLOT_BG, 0 };
    }
    if (StrEq(key, STR("cursor"))) {
        return (config_slot){ CONFIG_SLOT_CURSOR, 0 };
    }
    if (StrEq(key, STR("muted"))) {
        return (config_slot){ CONFIG_SLOT_PALETTE, 8 };
    }
    if (StrEq(key, STR("bright_foreground")) || StrEq(key, STR("bright-foreground"))) {
        return (config_slot){ CONFIG_SLOT_BRIGHT_FG, 0 };
    }
    if (ansi >= 0) {
        return (config_slot){ CONFIG_SLOT_PALETTE, (uint8_t)ansi };
    }
    if (StrStartsWith(key, STR("bright_")) || StrStartsWith(key, STR("bright-"))) {
        ansi = ConfigAnsiIndex(StrDrop(key, 7));
        return ansi < 0 ? none : (config_slot){ CONFIG_SLOT_PALETTE, (uint8_t)(8 + ansi) };
    }
    return none;
}

/* What a key in the table sets. */
static config_slot
ConfigSlotOf(str table, str key)
{
    bool general = ConfigIsGeneral(table), font_table = ConfigIsFontTable(table), root = !table.len;

    if (general && ConfigIsPadKey(key)) {
        return (config_slot){ CONFIG_SLOT_PAD, 0 };
    }
    if ((general || font_table || root) && ConfigIsFontSizeKey(key)) {
        return (config_slot){ CONFIG_SLOT_FONT_SIZE, 0 };
    }
    if ((general || font_table || root) && ConfigIsFontFamilyKey(key)) {
        return (config_slot){ CONFIG_SLOT_FONT_FAMILY, 0 };
    }
    if (font_table && StrEq(key, STR("fallbacks"))) {
        return (config_slot){ CONFIG_SLOT_FONT_FALLBACKS, 0 };
    }
    if (general && StrEq(key, STR("scrollback"))) {
        return (config_slot){ CONFIG_SLOT_SCROLLBACK, 0 };
    }
    if (general && StrEq(key, STR("shell"))) {
        return (config_slot){ CONFIG_SLOT_SHELL, 0 };
    }
    return ConfigColorSlot(table, key);
}

static void
ConfigSlotSet(config_slot slot, color_scheme *s, color c)
{
    assert(slot.palette < 16);
    switch (slot.kind) {
    case CONFIG_SLOT_FG:
        s->fg = c;
        s->palette[7] = c;
        break;
    case CONFIG_SLOT_BG:
        s->bg = c;
        s->palette[0] = c;
        break;
    case CONFIG_SLOT_CURSOR: s->cursor = c; break;
    case CONFIG_SLOT_PALETTE: s->palette[slot.palette] = c; break;
    case CONFIG_SLOT_BRIGHT_FG:
        s->palette[15] = c;
        s->cursor = c;
        break;
    default: break;
    }
}

static bool
ConfigHexByte(str s, size_t at, uint8_t *out)
{
    int hi = StrDigit(s.ptr[at], 16), lo = StrDigit(s.ptr[at + 1], 16);

    assert(at + 2 <= s.len);
    if (hi < 0 || lo < 0) {
        return false;
    }
    *out = (uint8_t)(hi * 16 + lo);
    return true;
}

static bool
ConfigParseColor(str s, color *out)
{
    if (s.len && s.ptr[0] == '#') {
        s = StrDrop(s, 1);
    }
    if (s.len == 3) {
        int r = StrDigit(s.ptr[0], 16), g = StrDigit(s.ptr[1], 16), b = StrDigit(s.ptr[2], 16);

        if (r < 0 || g < 0 || b < 0) {
            return false;
        }
        *out = (color){ (uint8_t)(r * 17), (uint8_t)(g * 17), (uint8_t)(b * 17), 255 };
        return true;
    }
    if (s.len != 6 && s.len != 8) {
        return false;
    }
    out->a = 255;
    return ConfigHexByte(s, 0, &out->r) && ConfigHexByte(s, 2, &out->g) && ConfigHexByte(s, 4, &out->b) &&
           (s.len == 6 || ConfigHexByte(s, 6, &out->a));
}

static bool
ConfigParseTable(config_parser *p)
{
    bool array;
    str name;

    assert(ConfigAt(p, '['));
    p->i++;
    array = ConfigAt(p, '[');
    if (array) {
        p->i++;
    }
    ConfigSkipSpaces(p);
    if (!ConfigParseKey(p, &name) || !ConfigAt(p, ']')) {
        return false;
    }
    p->i++;
    if (array) {
        if (!ConfigAt(p, ']')) {
            return false;
        }
        p->i++;
    }
    p->table = array ? (str){ "\0", 1 } : name;
    return ConfigExpectEol(p);
}

static bool
ConfigParseFallbacks(config_parser *p, config *c)
{
    if (!ConfigAt(p, '[')) {
        return false;
    }
    p->i++;
    c->font_fallbacks_len = 0;
    ConfigSkipSpaceComments(p);
    for (;;) {
        str value;

        if (p->i >= p->src.len) {
            return false;
        }
        if (ConfigAt(p, ']')) {
            p->i++;
            return true;
        }
        if (!ConfigParseString(p, &value) || !StrTrimSet(value, STR(" \t")).len ||
            c->font_fallbacks_len == CONFIG_MAX_FONT_FALLBACKS ||
            !ConfigFamilyInit(value, &c->font_fallbacks[c->font_fallbacks_len])) {
            return false;
        }
        c->font_fallbacks_len++;
        ConfigSkipSpaceComments(p);
        if (p->i >= p->src.len) {
            return false;
        }
        if (ConfigAt(p, ']')) {
            p->i++;
            return true;
        }
        if (!ConfigAt(p, ',')) {
            return false;
        }
        p->i++;
        ConfigSkipSpaceComments(p);
    }
}

/* Alacritty's way to name the font: normal = { family = "Name" } */
static bool
ConfigIsFontInline(const config_parser *p, str key)
{
    return ConfigIsFontTable(p->table) && StrEq(key, STR("normal")) && ConfigAt(p, '{');
}

static bool
ConfigParseFontInline(config_parser *p, config *c)
{
    p->i++;
    for (;;) {
        str key, value;
        float size;

        ConfigSkipSpaces(p);
        if (p->i >= p->src.len) {
            return false;
        }
        if (ConfigAt(p, '}')) {
            p->i++;
            return true;
        }
        if (ConfigAt(p, ',')) {
            p->i++;
            continue;
        }
        if (!ConfigParseKey(p, &key) || !ConfigAt(p, '=')) {
            return false;
        }
        p->i++;
        ConfigSkipSpaces(p);
        if (ConfigIsFontFamilyKey(key) && ConfigAtQuote(p)) {
            if (!ConfigParseString(p, &value) || (!c->font_family.len && !ConfigFamilyInit(value, &c->font_family))) {
                return false;
            }
        } else if (ConfigIsFontSizeKey(key)) {
            if (!ConfigParseNumber(p, &size)) {
                return false;
            }
            if (size > 0 && c->font_size == 0) {
                c->font_size = size;
            }
        } else if (!ConfigSkipValue(p)) {
            return false;
        }
    }
}

static bool
ConfigParseKeyValue(config_parser *p, config *c)
{
    config_slot slot;
    str key, value;
    color col;

    if (!ConfigParseKey(p, &key)) {
        return false;
    }
    ConfigSkipSpaces(p);
    if (!ConfigAt(p, '=')) {
        return false;
    }
    p->i++;
    ConfigSkipSpaces(p);
    slot = ConfigSlotOf(p->table, key);
    if (slot.kind == CONFIG_SLOT_PAD) {
        if (!ConfigParseInteger(p, &c->pad_px)) {
            return false;
        }
    } else if (slot.kind == CONFIG_SLOT_SCROLLBACK) {
        if (!ConfigParseInteger(p, &c->scrollback)) {
            return false;
        }
        c->scrollback = MIN(c->scrollback, CONFIG_MAX_SCROLLBACK);
    } else if (slot.kind == CONFIG_SLOT_SHELL) {
        if (!ConfigParseString(p, &value) || !StrToCstr(value, c->shell, sizeof c->shell)) {
            return false;
        }
    } else if (slot.kind == CONFIG_SLOT_FONT_SIZE) {
        float size;

        if (!ConfigParseNumber(p, &size) || size <= 0) {
            return false;
        }
        c->font_size = size;
    } else if (slot.kind == CONFIG_SLOT_FONT_FAMILY) {
        if (!ConfigParseString(p, &value) || !ConfigFamilyInit(value, &c->font_family)) {
            return false;
        }
    } else if (slot.kind == CONFIG_SLOT_FONT_FALLBACKS) {
        if (!ConfigParseFallbacks(p, c)) {
            return false;
        }
    } else if (ConfigIsFontInline(p, key)) {
        if (!ConfigParseFontInline(p, c)) {
            return false;
        }
    } else if (slot.kind != CONFIG_SLOT_NONE && ConfigAtQuote(p)) {
        if (!ConfigParseString(p, &value)) {
            return false;
        }
        if (ConfigParseColor(value, &col)) {
            ConfigSlotSet(slot, &c->scheme, col);
        }
    } else if (!ConfigSkipValue(p)) {
        return false;
    }
    return ConfigExpectEol(p);
}

static config_error
ConfigErrorAt(str src, size_t at)
{
    size_t pos = MIN(at, src.len), line_start = 0;
    uint32_t line = 1;

    for (size_t i = 0; i < pos; i++) {
        if (src.ptr[i] == '\n') {
            line++;
            line_start = i + 1;
        }
    }
    return (config_error){ pos, line, (uint32_t)(pos - line_start + 1) };
}

static int
ConfigParse(str src, const config *base, config *out, config_error *err)
{
    config_parser p = { .src = src };
    config c;

    if (StrStartsWith(src, STR("\xef\xbb\xbf"))) {
        p.src = StrDrop(src, 3);
    }
    if (base) {
        c = *base;
    } else {
        ConfigDefault(&c);
    }
    for (;;) {
        bool ok;

        ConfigSkipSpaceComments(&p);
        if (p.i >= p.src.len) {
            break;
        }
        ok = ConfigAt(&p, '[') ? ConfigParseTable(&p) : ConfigParseKeyValue(&p, &c);
        if (!ok) {
            if (err) {
                *err = ConfigErrorAt(p.src, p.i);
            }
            return -1;
        }
    }
    *out = c;
    return 0;
}

static void
ConfigOverlayFile(const char *path, config *c)
{
    config_error err;
    size_t len;
    arena memory = { 0 };
    uint8_t *bytes = PlatformFileRead(&memory, path, CONFIG_MAX_FILE, &len);

    if (bytes && ConfigParse((str){ (const char *)bytes, len }, c, c, &err)) {
        PlatformDiagnosticsReport("invalid config %s line %u column %u", path, err.line, err.col);
    }
    ArenaRelease(&memory);
}

static bool
ConfigEnvPath(char *buf, const char *env, const char *rel)
{
    char base[SPAWN_PATH_MAX];
    str b;
    int n;

    if (!PlatformEnvGet(env, base, sizeof base, &b)) {
        return false;
    }
    n = stbsp_snprintf(buf, SPAWN_PATH_MAX, "%.*s/%s", (int)b.len, b.ptr, rel);
    return n > 0 && n < SPAWN_PATH_MAX;
}

static bool
ConfigXdgPath(char buf[SPAWN_PATH_MAX], const char *rel)
{
    str out;

    return PlatformEnvUserPath(buf, SPAWN_PATH_MAX, "XDG_CONFIG_HOME", STR(".config"), StrCstr(rel), &out);
}

static void
ConfigCandidates(config_paths *paths)
{
    memset(paths->set, 0, sizeof paths->set);
#if defined(_WIN32)
    paths->set[0] = ConfigEnvPath(paths->path[0], "XDG_CONFIG_HOME", CONFIG_REL);
    paths->set[1] = ConfigEnvPath(paths->path[1], "APPDATA", CONFIG_REL) ||
                    ConfigEnvPath(paths->path[1], "USERPROFILE", "AppData/Roaming/" CONFIG_REL);
    paths->set[2] = ConfigEnvPath(paths->path[2], "USERPROFILE", ".config/" CONFIG_REL);
    paths->set[3] = ConfigEnvPath(paths->path[3], "HOME", ".config/" CONFIG_REL);
#elif defined(__APPLE__)
    paths->set[0] = ConfigEnvPath(paths->path[0], "XDG_CONFIG_HOME", CONFIG_REL);
    paths->set[1] = ConfigEnvPath(paths->path[1], "HOME", "Library/Application Support/" CONFIG_REL);
    paths->set[2] = ConfigEnvPath(paths->path[2], "HOME", ".config/" CONFIG_REL);
#else
    paths->set[0] = ConfigXdgPath(paths->path[0], CONFIG_REL);
#endif
}

static const char *
ConfigPick(const config_paths *paths, bool (*exists)(const char *path))
{
    const char *first = NULL;

    for (size_t i = 0; i < CONFIG_MAX_CANDIDATES; i++) {
        if (!paths->set[i]) {
            continue;
        }
        if (!first) {
            first = paths->path[i];
        }
        if (exists(paths->path[i])) {
            return paths->path[i];
        }
    }
    return first;
}

#if defined(__linux__)
static bool
ConfigIsViciDesktop(str desktop)
{
    str rest = desktop, name;

    while (StrSplit(&rest, ':', &name)) {
        if (StrEqNoCase(name, STR("vici"))) {
            return true;
        }
    }
    return false;
}

static bool
ConfigInViciSession(void)
{
    char buf[256];
    str desktop;

    return PlatformEnvGet("XDG_CURRENT_DESKTOP", buf, sizeof buf, &desktop) && ConfigIsViciDesktop(desktop);
}

static bool
ConfigOmarchyCurrentPath(char buf[SPAWN_PATH_MAX], const char *name)
{
    char rel[256];
    str out;

    return stbsp_snprintf(rel, sizeof rel, "omarchy/current/%s", name) < (int)sizeof rel &&
           PlatformEnvUserPath(buf, SPAWN_PATH_MAX, "XDG_STATE_HOME", STR(".local/state"), StrCstr(rel), &out);
}

static bool
ConfigOmarchyThemePath(char buf[SPAWN_PATH_MAX], const char *name)
{
    char rel[256];

    return stbsp_snprintf(rel, sizeof rel, "theme/%s", name) < (int)sizeof rel && ConfigOmarchyCurrentPath(buf, rel);
}

static bool
ConfigViciThemePath(char buf[SPAWN_PATH_MAX], const char *name)
{
    char rel[64];

    return stbsp_snprintf(rel, sizeof rel, "vici/current/theme/%s", name) < (int)sizeof rel && ConfigXdgPath(buf, rel);
}
#endif

static float
ConfigFontSizeFallback(const char *theme_colors)
{
    return theme_colors && PlatformFileExists(theme_colors) ? CONFIG_THEMED_FONT_SIZE : CONFIG_DEFAULT_FONT_SIZE;
}

static config
ConfigLoad(void)
{
    char buf[SPAWN_PATH_MAX];
    config_paths paths;
    const char *user;
    config c, alacritty;
    const char *theme_colors = NULL;

    ConfigDefault(&c);
    ConfigCandidates(&paths);
    user = ConfigPick(&paths, PlatformFileExists);
    if (user) {
        ConfigOverlayFile(user, &c);
    }
    ConfigOverlayFile("config.toml", &c);
#if defined(__linux__)
    {
        bool vici_last = ConfigInViciSession();

        if (!vici_last && ConfigViciThemePath(buf, "colors.toml")) {
            ConfigOverlayFile(buf, &c);
        }
        if (ConfigOmarchyThemePath(buf, "colors.toml")) {
            ConfigOverlayFile(buf, &c);
        }
        if (ConfigOmarchyThemePath(buf, "alacritty.toml")) {
            ConfigOverlayFile(buf, &c);
        }
        if (vici_last && ConfigViciThemePath(buf, "colors.toml")) {
            ConfigOverlayFile(buf, &c);
        }
    }
#endif
    ConfigDefault(&alacritty);
    if (ConfigXdgPath(buf, "alacritty/alacritty.toml")) {
        ConfigOverlayFile(buf, &alacritty);
    }
    if (c.font_size == 0 && alacritty.font_size != 0) {
        c.font_size = alacritty.font_size;
    }
#if defined(__linux__)
    if (ConfigOmarchyThemePath(buf, "colors.toml")) {
        theme_colors = buf;
    }
#endif
    if (c.font_size == 0) {
        c.font_size = ConfigFontSizeFallback(theme_colors);
    }
    return c;
}

static uint64_t
ConfigWatchStamp(void)
{
    char buf[SPAWN_PATH_MAX];
    config_paths paths;
    uint64_t stamp = PlatformFileStamp("config.toml");

    ConfigCandidates(&paths);
    for (size_t i = 0; i < CONFIG_MAX_CANDIDATES; i++) {
        if (paths.set[i]) {
            stamp = NumHash(stamp, PlatformFileStamp(paths.path[i]));
        }
    }
#if defined(__linux__)
    if (ConfigOmarchyCurrentPath(buf, "theme.name")) {
        stamp = NumHash(stamp, PlatformFileStamp(buf));
    }
    if (ConfigOmarchyThemePath(buf, "colors.toml")) {
        stamp = NumHash(stamp, PlatformFileStamp(buf));
    }
    if (ConfigOmarchyThemePath(buf, "alacritty.toml")) {
        stamp = NumHash(stamp, PlatformFileStamp(buf));
    }
    if (ConfigViciThemePath(buf, "colors.toml")) {
        stamp = NumHash(stamp, PlatformFileStamp(buf));
    }
#endif
    if (ConfigXdgPath(buf, "alacritty/alacritty.toml")) {
        stamp = NumHash(stamp, PlatformFileStamp(buf));
    }
    return stamp;
}

/* The slots a config is made of, in an order in which those that others set
   along with their own come last. */
static config_slot
ConfigSlotNth(int i)
{
    static const config_slot_kind kinds[] = {
        CONFIG_SLOT_FG,          CONFIG_SLOT_BG,        CONFIG_SLOT_CURSOR,         CONFIG_SLOT_PAD,
        CONFIG_SLOT_FONT_FAMILY, CONFIG_SLOT_FONT_SIZE, CONFIG_SLOT_FONT_FALLBACKS, CONFIG_SLOT_SCROLLBACK,
        CONFIG_SLOT_SHELL,
    };
    int n = sizeof kinds / sizeof *kinds;

    assert(i >= 0 && i < CONFIG_SLOTS);
    return i < n ? (config_slot){ kinds[i], 0 } : (config_slot){ CONFIG_SLOT_PALETTE, (uint8_t)(i - n) };
}

static bool
ConfigSlotEq(config_slot a, config_slot b)
{
    return a.kind == b.kind && a.palette == b.palette;
}

static bool
ConfigColorEq(color a, color b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

static bool
ConfigSlotSame(config_slot slot, const config *a, const config *b)
{
    switch (slot.kind) {
    case CONFIG_SLOT_FG: return ConfigColorEq(a->scheme.fg, b->scheme.fg);
    case CONFIG_SLOT_BG: return ConfigColorEq(a->scheme.bg, b->scheme.bg) && a->scheme.bg.a == b->scheme.bg.a;
    case CONFIG_SLOT_CURSOR: return ConfigColorEq(a->scheme.cursor, b->scheme.cursor);
    case CONFIG_SLOT_PALETTE: return ConfigColorEq(a->scheme.palette[slot.palette], b->scheme.palette[slot.palette]);
    case CONFIG_SLOT_PAD: return a->pad_px == b->pad_px;
    case CONFIG_SLOT_SCROLLBACK: return a->scrollback == b->scrollback;
    case CONFIG_SLOT_SHELL: return !strcmp(a->shell, b->shell);
    case CONFIG_SLOT_FONT_FAMILY: return StrEq(ConfigFontFamilyName(&a->font_family), ConfigFontFamilyName(&b->font_family));
    case CONFIG_SLOT_FONT_SIZE: return a->font_size == b->font_size;
    case CONFIG_SLOT_FONT_FALLBACKS:
        for (int i = 0; i < a->font_fallbacks_len && i < b->font_fallbacks_len; i++) {
            if (!StrEq(ConfigFontFamilyName(&a->font_fallbacks[i]), ConfigFontFamilyName(&b->font_fallbacks[i]))) {
                return false;
            }
        }
        return a->font_fallbacks_len == b->font_fallbacks_len;
    default: return true;
    }
}

static void
ConfigSlotCopy(config_slot slot, config *to, const config *from)
{
    switch (slot.kind) {
    case CONFIG_SLOT_FG: to->scheme.fg = from->scheme.fg; break;
    case CONFIG_SLOT_BG: to->scheme.bg = from->scheme.bg; break;
    case CONFIG_SLOT_CURSOR: to->scheme.cursor = from->scheme.cursor; break;
    case CONFIG_SLOT_PALETTE: to->scheme.palette[slot.palette] = from->scheme.palette[slot.palette]; break;
    case CONFIG_SLOT_PAD: to->pad_px = from->pad_px; break;
    case CONFIG_SLOT_SCROLLBACK: to->scrollback = from->scrollback; break;
    case CONFIG_SLOT_SHELL: memcpy(to->shell, from->shell, sizeof to->shell); break;
    case CONFIG_SLOT_FONT_FAMILY: to->font_family = from->font_family; break;
    case CONFIG_SLOT_FONT_SIZE: to->font_size = from->font_size; break;
    case CONFIG_SLOT_FONT_FALLBACKS:
        memcpy(to->font_fallbacks, from->font_fallbacks, sizeof to->font_fallbacks);
        to->font_fallbacks_len = from->font_fallbacks_len;
        break;
    default: break;
    }
}

/* Whether a key that sets one slot sets the other along with it: see ConfigSlotSet. */
static bool
ConfigSlotCovers(config_slot set, config_slot other)
{
    switch (set.kind) {
    case CONFIG_SLOT_FG: return other.kind == CONFIG_SLOT_PALETTE && other.palette == 7;
    case CONFIG_SLOT_BG: return other.kind == CONFIG_SLOT_PALETTE && other.palette == 0;
    case CONFIG_SLOT_BRIGHT_FG: return other.kind == CONFIG_SLOT_CURSOR || (other.kind == CONFIG_SLOT_PALETTE && other.palette == 15);
    default: return false;
    }
}

static const char *
ConfigSlotTable(config_slot slot)
{
    switch (slot.kind) {
    case CONFIG_SLOT_PALETTE: return slot.palette < 8 ? "normal" : "bright";
    case CONFIG_SLOT_PAD:
    case CONFIG_SLOT_SCROLLBACK:
    case CONFIG_SLOT_SHELL: return "general";
    case CONFIG_SLOT_FONT_FAMILY:
    case CONFIG_SLOT_FONT_SIZE:
    case CONFIG_SLOT_FONT_FALLBACKS: return "font";
    default: return "";
    }
}

/* Whether that is the slot's table, by any of its names. */
static bool
ConfigIsSlotTable(config_slot slot, str table)
{
    if (StrEq(table, StrCstr(ConfigSlotTable(slot)))) {
        return true;
    }
    switch (slot.kind) {
    case CONFIG_SLOT_PALETTE: return StrEq(table, slot.palette < 8 ? STR("colors.normal") : STR("colors.bright"));
    case CONFIG_SLOT_FONT_FAMILY:
    case CONFIG_SLOT_FONT_SIZE:
    case CONFIG_SLOT_FONT_FALLBACKS: return StrEq(table, STR("fonts"));
    default: return false;
    }
}

static bool
ConfigAppendQuoted(str_buf *out, str s)
{
    bool ok = StrBufAppendByte(out, '"');

    for (size_t i = 0; i < s.len; i++) {
        uint8_t c = (uint8_t)s.ptr[i];

        if (c < 0x20 || c == 0x7F) {
            ok = ok && StrBufAppendFmt(out, "\\u%04X", c);
        } else {
            ok = ok && (!(c == '"' || c == '\\') || StrBufAppendByte(out, '\\')) && StrBufAppendByte(out, (char)c);
        }
    }
    return ok && StrBufAppendByte(out, '"');
}

static bool
ConfigAppendColor(str_buf *out, color c, bool alpha)
{
    return StrBufAppendFmt(out, "\"#%02x%02x%02x", c.r, c.g, c.b) && (!alpha || c.a == 255 || StrBufAppendFmt(out, "%02x", c.a)) &&
           StrBufAppendByte(out, '"');
}

/* In as few digits as read back the same. */
static bool
ConfigAppendNumber(str_buf *out, float number)
{
    char buf[64];
    float read;
    int digits = 6;

    do {
        stbsp_snprintf(buf, sizeof buf, "%.*g", digits, (double)number);
    } while (++digits <= 9 && (!StrParseFloat(StrCstr(buf), &read) || read != number));
    return StrBufAppend(out, StrCstr(buf));
}

/* A palette key in a table of colors of any kind says so if it is bright. */
static bool
ConfigAppendKey(str_buf *out, config_slot slot, bool meta)
{
    switch (slot.kind) {
    case CONFIG_SLOT_FG: return StrBufAppend(out, STR("foreground"));
    case CONFIG_SLOT_BG: return StrBufAppend(out, STR("background"));
    case CONFIG_SLOT_CURSOR: return StrBufAppend(out, STR("cursor"));
    case CONFIG_SLOT_PALETTE:
        return (!meta || slot.palette < 8 || StrBufAppend(out, STR("bright_"))) &&
               StrBufAppend(out, StrCstr(config_ansi_names[slot.palette % 8]));
    case CONFIG_SLOT_PAD: return StrBufAppend(out, STR("pad"));
    case CONFIG_SLOT_SCROLLBACK: return StrBufAppend(out, STR("scrollback"));
    case CONFIG_SLOT_SHELL: return StrBufAppend(out, STR("shell"));
    case CONFIG_SLOT_FONT_FAMILY: return StrBufAppend(out, STR("family"));
    case CONFIG_SLOT_FONT_SIZE: return StrBufAppend(out, STR("size"));
    case CONFIG_SLOT_FONT_FALLBACKS: return StrBufAppend(out, STR("fallbacks"));
    default: return false;
    }
}

static bool
ConfigAppendValue(str_buf *out, config_slot slot, const config *c)
{
    switch (slot.kind) {
    case CONFIG_SLOT_FG: return ConfigAppendColor(out, c->scheme.fg, true);
    case CONFIG_SLOT_BG: return ConfigAppendColor(out, c->scheme.bg, true);
    case CONFIG_SLOT_CURSOR: return ConfigAppendColor(out, c->scheme.cursor, true);
    case CONFIG_SLOT_PALETTE: return ConfigAppendColor(out, c->scheme.palette[slot.palette], false);
    case CONFIG_SLOT_PAD: return StrBufAppendFmt(out, "%u", c->pad_px);
    case CONFIG_SLOT_SCROLLBACK: return StrBufAppendFmt(out, "%u", c->scrollback);
    case CONFIG_SLOT_SHELL: return ConfigAppendQuoted(out, StrCstr(c->shell));
    case CONFIG_SLOT_FONT_FAMILY: return ConfigAppendQuoted(out, ConfigFontFamilyName(&c->font_family));
    case CONFIG_SLOT_FONT_SIZE: return ConfigAppendNumber(out, c->font_size);
    case CONFIG_SLOT_FONT_FALLBACKS:
        if (!StrBufAppendByte(out, '[')) {
            return false;
        }
        for (int i = 0; i < c->font_fallbacks_len; i++) {
            if ((i && !StrBufAppend(out, STR(", "))) || !ConfigAppendQuoted(out, ConfigFontFamilyName(&c->font_fallbacks[i]))) {
                return false;
            }
        }
        return StrBufAppendByte(out, ']');
    default: return false;
    }
}

/* The last key to set a slot is the one that counts. src parses. */
static config_place
ConfigFind(str src, config_slot slot)
{
    config_parser p = { .src = src, .i = StrStartsWith(src, STR("\xef\xbb\xbf")) ? 3 : 0 };
    config_place at = { .how = CONFIG_PUT_TABLE, .start = src.len, .end = src.len };

    if (!ConfigSlotTable(slot)[0]) {
        at = (config_place){ CONFIG_PUT_TOP, p.i, p.i };
    }
    for (;;) {
        size_t start, end;
        config_slot set;
        bool covers;
        str key;

        ConfigSkipSpaceComments(&p);
        if (p.i >= src.len) {
            return at;
        }
        if (ConfigAt(&p, '[')) {
            if (!ConfigParseTable(&p)) {
                return at;
            }
            if (at.how <= CONFIG_PUT_LINE && ConfigIsSlotTable(slot, p.table)) {
                at = (config_place){ CONFIG_PUT_LINE, p.i, p.i };
            }
            continue;
        }
        if (!ConfigParseKey(&p, &key)) {
            return at;
        }
        ConfigSkipSpaces(&p);
        assert(ConfigAt(&p, '='));
        p.i++;
        ConfigSkipSpaces(&p);
        start = p.i;
        set = ConfigSlotOf(p.table, key);
        /* The inline font only counts where the font has no keys of its own. */
        covers = ConfigSlotCovers(set, slot) || (at.how != CONFIG_PUT_OVER && ConfigIsFontInline(&p, key) &&
                                                 (slot.kind == CONFIG_SLOT_FONT_FAMILY || slot.kind == CONFIG_SLOT_FONT_SIZE));
        if (!ConfigSkipValue(&p)) {
            return at;
        }
        end = start + StrTrimRightSet(StrSlice(src, start, p.i), STR(" \t")).len;
        ConfigExpectEol(&p);
        if (ConfigSlotEq(set, slot)) {
            at = (config_place){ CONFIG_PUT_OVER, start, end };
        } else if (covers) {
            at = (config_place){ CONFIG_PUT_AFTER, p.i, p.i };
        } else if (at.how <= CONFIG_PUT_LINE && ConfigIsSlotTable(slot, p.table)) {
            at = (config_place){ CONFIG_PUT_LINE, p.i, p.i };
        }
    }
}

/* Set one slot to what it is in c. The rest of the text stays as it is. */
static bool
ConfigPut(str_buf *text, config_slot slot, const config *c)
{
    str src = StrBufView(text), before, after;
    str eol = StrFindStr(src, STR("\r\n")) != STR_NPOS ? STR("\r\n") : STR("\n");
    config_place at = ConfigFind(src, slot);
    str_buf out = { 0 };
    bool ok;

    assert(at.start <= at.end && at.end <= src.len);
    before = StrTake(src, at.start);
    after = StrDrop(src, at.end);
    ok = StrBufAppend(&out, before);
    if (at.how != CONFIG_PUT_OVER) {
        if (at.how != CONFIG_PUT_TOP && before.len && !StrEndsWith(before, STR("\n")) && !StrEndsWith(before, STR("\r"))) {
            ok = ok && StrBufAppend(&out, eol);
        }
        if (at.how == CONFIG_PUT_TABLE) {
            ok = ok && (!before.len || StrBufAppend(&out, eol)) && StrBufAppendFmt(&out, "[%s]", ConfigSlotTable(slot)) &&
                 StrBufAppend(&out, eol);
        }
        ok = ok && ConfigAppendKey(&out, slot, at.how == CONFIG_PUT_AFTER) && StrBufAppend(&out, STR(" = "));
    }
    ok = ok && ConfigAppendValue(&out, slot, c);
    if (at.how != CONFIG_PUT_OVER) {
        ok = ok && StrBufAppend(&out, eol) && (at.how != CONFIG_PUT_TOP || !after.len || StrBufAppend(&out, eol));
    }
    ok = ok && StrBufAppend(&out, after);
    if (!ok) {
        ArenaRelease(&out.memory);
        return false;
    }
    ArenaRelease(&text->memory);
    *text = out;
    return true;
}

/* Change the text of a config file so that it says want, and nothing in it
   that says so already. */
static bool
ConfigEdit(str_buf *text, const config *want)
{
    for (int i = 0; i < CONFIG_SLOTS; i++) {
        config_slot slot = ConfigSlotNth(i);
        config now;

        if (ConfigParse(StrBufView(text), NULL, &now, NULL)) {
            return false;
        }
        if (!ConfigSlotSame(slot, &now, want) && !ConfigPut(text, slot, want)) {
            return false;
        }
    }
    return true;
}

#if PLATFORM_HAS_SETTINGS
/* Put what differs between the two in the user's file. The rest may be from
   elsewhere, and does not belong in there. */
static bool
ConfigSave(const config *old, const config *next)
{
    config_paths paths;
    config want;
    const char *path;
    str_buf text = { 0 };
    size_t len = SIZE_MAX;
    uint8_t *bytes;
    arena memory = { 0 };
    bool changed = false, ok = true;

    ConfigCandidates(&paths);
    path = ConfigPick(&paths, PlatformFileExists);
    if (!path) {
        PlatformDiagnosticsReport("cannot save the settings: there is no folder for them");
        return false;
    }
    bytes = PlatformFileRead(&memory, path, CONFIG_MAX_FILE, &len);
    if (bytes) {
        ok = StrBufAppend(&text, (str){ (const char *)bytes, len });
    } else if (len && PlatformFileExists(path)) {
        ok = false;
    }
    ArenaRelease(&memory);
    if (!ok || ConfigParse(StrBufView(&text), NULL, &want, NULL)) {
        PlatformDiagnosticsReport("cannot save the settings: %s cannot be read", path);
        ArenaRelease(&text.memory);
        return false;
    }
    for (int i = 0; i < CONFIG_SLOTS; i++) {
        config_slot slot = ConfigSlotNth(i);

        if (!ConfigSlotSame(slot, old, next)) {
            ConfigSlotCopy(slot, &want, next);
            changed = true;
        }
    }
    ok = !changed || (ConfigEdit(&text, &want) && PlatformFileWrite(path, StrBufView(&text)));
    if (!ok) {
        PlatformDiagnosticsReport("cannot save the settings: %s cannot be written", path);
    }
    ArenaRelease(&text.memory);
    return ok;
}
#endif

static uint32_t
ConfigColorRgb(color c)
{
    return (uint32_t)c.r << 16 | (uint32_t)c.g << 8 | c.b;
}

static void
ConfigSetRgb(color *c, uint32_t was, uint32_t rgb)
{
    if (rgb != was) {
        *c = (color){ (uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb, c->a };
    }
}

static setting
ConfigNumber(const char *label, float number, float min, float max, float step)
{
    return (setting){
        .kind = SETTING_NUMBER, .label = label, .number = number, .step = step,
        .min = MIN(number, min), .max = MAX(number, max),
    };
}

static setting
ConfigColors(const char *label, const color *colors, int n)
{
    setting s = { .kind = SETTING_COLORS, .label = label, .colors_len = n, .names = n > 1 ? config_ansi_names : NULL };

    for (int i = 0; i < n; i++) {
        s.colors[i] = ConfigColorRgb(colors[i]);
    }
    return s;
}

static void
ConfigToSettings(const config *c, settings *s)
{
    setting *list = s->list;
    str family = STR(FONTSOURCE_DEFAULT_FAMILY);
    int n = 0;

    memset(s, 0, sizeof *s);
    s->len = CONFIG_SETTINGS;
    ConfigFamily(c, &family);
    list[CONFIG_SETTING_SHELL] = (setting){ .kind = SETTING_SHELL, .label = "Shell" };
    StrToCstr(StrCstr(c->shell), list[CONFIG_SETTING_SHELL].text, SETTING_TEXT_MAX);
    list[CONFIG_SETTING_FONT] = (setting){ .kind = SETTING_FONT, .label = "Font" };
    StrToCstr(family, list[CONFIG_SETTING_FONT].text, SETTING_TEXT_MAX);
    list[CONFIG_SETTING_FALLBACKS] = (setting){ .kind = SETTING_TEXT, .label = "Fallback fonts" };
    for (int i = 0; i < c->font_fallbacks_len; i++) {
        str name = ConfigFontFamilyName(&c->font_fallbacks[i]);

        n += stbsp_snprintf(list[CONFIG_SETTING_FALLBACKS].text + n, SETTING_TEXT_MAX - n, "%s%.*s", i ? ", " : "", (int)name.len,
                            name.ptr);
        assert(n < SETTING_TEXT_MAX);
    }
    list[CONFIG_SETTING_SIZE] = ConfigNumber("Font size", c->font_size, 4, 96, 1);
    list[CONFIG_SETTING_PAD] = ConfigNumber("Padding", (float)c->pad_px, 0, 200, 1);
    list[CONFIG_SETTING_OPACITY] = ConfigNumber("Opacity (%)", roundf((float)c->scheme.bg.a * 100 / 255), 10, 100, 5);
    list[CONFIG_SETTING_SCROLLBACK] = ConfigNumber("Scrollback (lines)", (float)c->scrollback, 0, CONFIG_MAX_SCROLLBACK, 1000);
    list[CONFIG_SETTING_FG] = ConfigColors("Text", &c->scheme.fg, 1);
    list[CONFIG_SETTING_BG] = ConfigColors("Background", &c->scheme.bg, 1);
    list[CONFIG_SETTING_CURSOR] = ConfigColors("Cursor", &c->scheme.cursor, 1);
    list[CONFIG_SETTING_NORMAL] = ConfigColors("Normal colors", c->scheme.palette, 8);
    list[CONFIG_SETTING_BRIGHT] = ConfigColors("Bright colors", c->scheme.palette + 8, 8);
}

/* base with what was changed in its settings. */
static void
ConfigFromSettings(const config *base, const settings *s, config *out)
{
    const setting *is = s->list, *was;
    settings old;
    str rest, name;

    ConfigToSettings(base, &old);
    was = old.list;
    *out = *base;
    if (strcmp(is[CONFIG_SETTING_SHELL].text, was[CONFIG_SETTING_SHELL].text)) {
        StrToCstr(StrTrim(StrCstr(is[CONFIG_SETTING_SHELL].text)), out->shell, sizeof out->shell);
    }
    if (is[CONFIG_SETTING_SCROLLBACK].number != was[CONFIG_SETTING_SCROLLBACK].number) {
        out->scrollback = (uint32_t)roundf(is[CONFIG_SETTING_SCROLLBACK].number);
    }
    if (strcmp(is[CONFIG_SETTING_FONT].text, was[CONFIG_SETTING_FONT].text)) {
        ConfigFamilyInit(StrTrim(StrCstr(is[CONFIG_SETTING_FONT].text)), &out->font_family);
    }
    if (strcmp(is[CONFIG_SETTING_FALLBACKS].text, was[CONFIG_SETTING_FALLBACKS].text)) {
        rest = StrCstr(is[CONFIG_SETTING_FALLBACKS].text);
        out->font_fallbacks_len = 0;
        while (out->font_fallbacks_len < CONFIG_MAX_FONT_FALLBACKS && StrSplit(&rest, ',', &name)) {
            name = StrTrim(name);
            if (name.len && ConfigFamilyInit(name, &out->font_fallbacks[out->font_fallbacks_len])) {
                out->font_fallbacks_len++;
            }
        }
    }
    if (is[CONFIG_SETTING_SIZE].number != was[CONFIG_SETTING_SIZE].number) {
        out->font_size = is[CONFIG_SETTING_SIZE].number;
    }
    if (is[CONFIG_SETTING_PAD].number != was[CONFIG_SETTING_PAD].number) {
        out->pad_px = (uint32_t)roundf(is[CONFIG_SETTING_PAD].number);
    }
    if (is[CONFIG_SETTING_OPACITY].number != was[CONFIG_SETTING_OPACITY].number) {
        out->scheme.bg.a = (uint8_t)roundf(is[CONFIG_SETTING_OPACITY].number * 255 / 100);
    }
    ConfigSetRgb(&out->scheme.fg, was[CONFIG_SETTING_FG].colors[0], is[CONFIG_SETTING_FG].colors[0]);
    ConfigSetRgb(&out->scheme.bg, was[CONFIG_SETTING_BG].colors[0], is[CONFIG_SETTING_BG].colors[0]);
    ConfigSetRgb(&out->scheme.cursor, was[CONFIG_SETTING_CURSOR].colors[0], is[CONFIG_SETTING_CURSOR].colors[0]);
    for (int i = 0; i < 8; i++) {
        ConfigSetRgb(&out->scheme.palette[i], was[CONFIG_SETTING_NORMAL].colors[i], is[CONFIG_SETTING_NORMAL].colors[i]);
        ConfigSetRgb(&out->scheme.palette[8 + i], was[CONFIG_SETTING_BRIGHT].colors[i], is[CONFIG_SETTING_BRIGHT].colors[i]);
    }
}
