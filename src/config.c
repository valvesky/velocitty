#include "config.h"

#include <math.h>
#include <stdlib.h>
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
        if (++i >= raw.len) {
            return false;
        }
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

static void
ConfigSlotSet(config_slot slot, color_scheme *s, color c)
{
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
    case CONFIG_SLOT_NONE: break;
    }
}

static bool
ConfigHexByte(str s, size_t at, uint8_t *out)
{
    int hi = StrDigit(s.ptr[at], 16), lo = StrDigit(s.ptr[at + 1], 16);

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
    bool general, font_table, settings;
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
    general = ConfigIsGeneral(p->table);
    font_table = ConfigIsFontTable(p->table);
    settings = general || font_table || !p->table.len;
    slot = ConfigColorSlot(p->table, key);
    if (general && ConfigIsPadKey(key)) {
        if (!ConfigParseInteger(p, &c->pad_px)) {
            return false;
        }
    } else if (settings && ConfigIsFontSizeKey(key)) {
        float size;

        if (!ConfigParseNumber(p, &size) || size <= 0) {
            return false;
        }
        c->font_size = size;
    } else if (settings && ConfigIsFontFamilyKey(key)) {
        if (!ConfigParseString(p, &value) || !ConfigFamilyInit(value, &c->font_family)) {
            return false;
        }
    } else if (font_table && StrEq(key, STR("fallbacks"))) {
        if (!ConfigParseFallbacks(p, c)) {
            return false;
        }
    } else if (font_table && StrEq(key, STR("normal")) && ConfigAt(p, '{')) {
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
    size_t pos = at < src.len ? at : src.len, line_start = 0;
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
    uint8_t *bytes = PlatformFileRead(path, CONFIG_MAX_FILE, &len);

    if (!bytes) {
        return;
    }
    if (ConfigParse((str){ (const char *)bytes, len }, c, c, &err)) {
        PlatformDiagnosticsReport("invalid config %s line %u column %u", path, err.line, err.col);
    }
    free(bytes);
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

static inline uint64_t
ConfigMix(uint64_t a, uint64_t b)
{
    return a * 0x9e3779b97f4a7c15ull ^ b;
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
            stamp = ConfigMix(stamp, PlatformFileStamp(paths.path[i]));
        }
    }
#if defined(__linux__)
    if (ConfigOmarchyCurrentPath(buf, "theme.name")) {
        stamp = ConfigMix(stamp, PlatformFileStamp(buf));
    }
    if (ConfigOmarchyThemePath(buf, "colors.toml")) {
        stamp = ConfigMix(stamp, PlatformFileStamp(buf));
    }
    if (ConfigOmarchyThemePath(buf, "alacritty.toml")) {
        stamp = ConfigMix(stamp, PlatformFileStamp(buf));
    }
    if (ConfigViciThemePath(buf, "colors.toml")) {
        stamp = ConfigMix(stamp, PlatformFileStamp(buf));
    }
#endif
    if (ConfigXdgPath(buf, "alacritty/alacritty.toml")) {
        stamp = ConfigMix(stamp, PlatformFileStamp(buf));
    }
    return stamp;
}
